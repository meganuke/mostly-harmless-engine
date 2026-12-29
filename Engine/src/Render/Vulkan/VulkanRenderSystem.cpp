#include "Render/Vulkan/VulkanRenderSystem.h"
#include "Render/TransparentSort.h"

#include "MostlyHarmless/FarDepth.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Jobs.h"
#include "Render/ParallelSort.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Decal.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/HalfRes.h"
#include "MostlyHarmless/SkyImage.h"
#include "MostlyHarmless/StencilLight.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/TextureCodec.h"
#include "MostlyHarmless/Types.h"
#include "MostlyHarmless/VisualStyle.h"
#include "MostlyHarmless/Window.h"
#include "Platform.h"
#include "Render/MeshDrawPlan.h"
#include "Render/Vulkan/VulkanCommon.h"
#include "Render/Vulkan/VulkanGpuBuffer.h"
#include "Render/Vulkan/VulkanGpuTexture.h"
#include "Render/Vulkan/VulkanProgram.h"
#include "Render/DepthOfField.h"
#include "Render/GradeLut.h"
#include "Render/ShadowMaps.h"
#include "Render/TemporalJitter.h"

#include <SDL_vulkan.h>

#include <algorithm>
#include <tuple>
#include <vector>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>

namespace mh
{
namespace
{

// Written outside render passes, in order, on a normal frame.
// Geometry time is (AfterScene - Start) plus the transparent pass.
constexpr std::uint32_t kGpuStampStart = 0;
constexpr std::uint32_t kGpuStampAfterScene = 1;
constexpr std::uint32_t kGpuStampAfterShadow = 2;
// World matrices one frame can hand to instanced draws: 4 MB per frame in flight. The shadow
// pass takes a fresh range per face, so this is well above the mesh count of a scene.
constexpr std::uint32_t kMaxFrameInstances = 65536;
constexpr std::uint32_t kGpuStampAfterLight = 3;
constexpr std::uint32_t kGpuStampAfterTransparent = 4;
constexpr std::uint32_t kGpuStampAfterBloom = 5;
constexpr std::uint32_t kGpuStampAfterPost = 6;

bool isParticleDistortionShader(const std::string& shader)
{
    return shader == "particle_distortion" || shader == "particle_distortion_additive";
}

bool shaderSamplesScene(const std::string& shader)
{
    return isParticleDistortionShader(shader) || shader == "water";
}

struct TemporalPush
{
    float invViewProj[16];
    float prevViewProj[16];
    float flags[4];
};
static_assert(sizeof(TemporalPush) == 144, "temporal push is two mat4s and a vec4");

struct MotionPush
{
    Matrix4 mvp;
    Matrix4 prevMvp;
};
static_assert(sizeof(MotionPush) == 128, "motion push is two mat4s");

struct OutlinePush
{
    Matrix4 mvp;
    Matrix4 model;
    float color[4];
    float lodFade;
    float lodInvert;
    float dissolve;
    float dissolveStyle;
    float sweepMinY;
    float sweepHeight;
};
static_assert(sizeof(OutlinePush) == VulkanPipelines::kOutlinePushConstantSize, "outline push is 168 bytes");
static_assert(offsetof(OutlinePush, color) == 128, "outline color follows the two matrices");
static_assert(offsetof(OutlinePush, lodFade) == 144, "outline lod follows the color");
static_assert(offsetof(OutlinePush, sweepHeight) == 164, "outline sweep is the last float");

VkImageView textureSampleView(Texture* texture)
{
    if (!texture || !texture->gpu())
    {
        return VK_NULL_HANDLE;
    }
    return static_cast<const VulkanGpuTexture*>(texture->gpu())->sampleView();
}

bool halfShaderShipped(const char* name)
{
    return name &&
           (std::strcmp(name, "particle_half") == 0 || std::strcmp(name, "transparent_half") == 0 ||
            std::strcmp(name, "particle_distortion_half") == 0 ||
            std::strcmp(name, "particle_distortion_additive_half") == 0);
}

bool halfDistortionShader(const char* name)
{
    return name &&
           (std::strcmp(name, "particle_distortion_half") == 0 ||
            std::strcmp(name, "particle_distortion_additive_half") == 0);
}

struct TransparentPush
{
    Matrix4 mvp;
    Matrix4 model;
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
};
static_assert(
    offsetof(TransparentPush, invResolution) == VulkanPipelines::kPushConstantSize + 16u,
    "distortion invResolution must follow the color vec4");
static_assert(
    offsetof(TransparentPush, camera) == VulkanPipelines::kPushConstantSize + 32u,
    "Fresnel camera must follow the transparent pad");
static_assert(
    offsetof(TransparentPush, dissolve) == VulkanPipelines::kPushConstantSize + 48u,
    "dissolve follows the Fresnel camera");
static_assert(
    offsetof(TransparentPush, dissolveStyle) == VulkanPipelines::kPushConstantSize + 52u,
    "dissolve style follows dissolve");
static_assert(
    offsetof(TransparentPush, sweepMinY) == VulkanPipelines::kPushConstantSize + 56u,
    "sweep min Y follows dissolve style");
static_assert(
    offsetof(TransparentPush, sweepHeight) == VulkanPipelines::kPushConstantSize + 60u,
    "sweep height follows sweep min Y");
static_assert(
    offsetof(TransparentPush, fxColor) == VulkanPipelines::kPushConstantSize + 64u,
    "sprite fx color follows the sweep block");
static_assert(
    offsetof(TransparentPush, fx0) == VulkanPipelines::kPushConstantSize + 80u,
    "sprite fx op 0 follows the fx color");
static_assert(
    offsetof(TransparentPush, fx1) == VulkanPipelines::kPushConstantSize + 96u,
    "sprite fx op 1 follows op 0");
static_assert(
    offsetof(TransparentPush, fx2) == VulkanPipelines::kPushConstantSize + 112u,
    "sprite fx op 2 follows op 1");
static_assert(
    sizeof(TransparentPush) == VulkanPipelines::kTransparentPushConstantSize,
    "transparent push constant size");

void writeSpriteFx(TransparentPush& push, const SpriteFxBlock& fx, bool multiply)
{
    for (int i = 0; i < 4; ++i)
    {
        push.fxColor[i] = fx.color[i];
        push.fx0[i] = fx.op[0][i];
        push.fx1[i] = fx.op[1][i];
        push.fx2[i] = fx.op[2][i];
    }
    push.pad[1] = multiply ? 1.f : 0.f;
}

Matrix4 glClipToVulkan(const Matrix4& projection)
{
    Matrix4 convert = Matrix4::identity();
    convert.m[10] = 0.5f;
    convert.m[14] = 0.5f;
    return convert * projection;
}

} // namespace

VulkanRenderSystem::~VulkanRenderSystem()
{
    shutdown();
}

void VulkanRenderSystem::setVsync(bool enabled)
{
    const bool changed = m_swapchain.vsync() != enabled;
    m_swapchain.setVsync(enabled);
    if (changed && m_swapchain.handle() && m_window)
    {
        recreateSwapchain(m_window->width(), m_window->height());
    }
}

bool VulkanRenderSystem::init(Window& window)
{
    m_window = &window;
    if (!m_device.create(window.native()))
    {
        return false;
    }
    if (!m_swapchain.create(m_device, static_cast<uint32_t>(window.width()), static_cast<uint32_t>(window.height())))
    {
        return false;
    }
    m_programFactory = std::make_unique<VulkanProgramFactory>(&m_device);
    m_bufferFactory = std::make_unique<VulkanGpuBufferFactory>(&m_device);
    m_textureFactory = std::make_unique<VulkanGpuTextureFactory>(&m_device);
    m_meshes = std::make_unique<VulkanGpuMeshCache>(*m_bufferFactory);
    m_meshes->setPackedVertices(m_device.packedVertices());
    // The scene's size. It is the swapchain's here: a project's render scale arrives after
    // init, and beginFrame makes the targets again when it does.
    m_renderExtent = wantedRenderExtent();
    if (!m_swapchain.handle())
    {
        // The window was opened minimized: it has no size, so there is no swapchain to
        // draw into. The rest is made as for the size the window says it will have, and
        // no frame is drawn until beginFrame finds the window with a size and makes the
        // swapchain, and the targets again at its size (m_needsResize).
        int width = 0;
        int height = 0;
        scaledRenderSize(std::max(window.width(), 64), std::max(window.height(), 64), activeRenderScale(), width, height);
        m_renderExtent = {static_cast<uint32_t>(std::max(width, 1)), static_cast<uint32_t>(std::max(height, 1))};
        m_needsResize = true;
        logInfo("Vulkan: the window has no size yet (minimized); drawing starts when it is shown");
    }
    if (!createFrames() ||
        !m_targets.createPasses(m_device.device()) ||
        !m_targets.createTargets(m_device, *m_textureFactory, m_renderExtent.width, m_renderExtent.height) ||
        !m_descriptors.create(m_device))
    {
        return false;
    }
    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        if (!m_descriptors.writeFrameUbo(i, *m_frames[i].ubo, sizeof(FrameUBO)) ||
            !m_frames[i].clusters ||
            !m_descriptors.writeFrameClusters(
                i, *m_frames[i].clusters, sizeof(std::uint32_t) * static_cast<std::size_t>(kClusterMaxWords)) ||
            !m_frames[i].skin ||
            !m_descriptors.writeSkinUbo(i, *m_frames[i].skin, sizeof(SkinPaletteBlock)))
        {
            return false;
        }
    }
    m_descriptors.writeGBuffer(m_targets);
    m_descriptors.writeBloom(m_targets);
    if (!ensureFogPictures())
    {
        return false;
    }
    if (!m_targets.createShadows(m_device, m_shadowAtlas.layout().width, m_shadowAtlas.layout().height))
    {
        return false;
    }
    m_descriptors.writeShadow(m_targets.shadowAtlasView());
    if (!m_pipelines.create(
            m_device,
            *m_programFactory,
            m_descriptors,
            m_targets.geometryPass(),
            m_targets.lightingPass(),
            m_targets.transparentPass(),
            m_swapchain.renderPass(),
            m_targets.bloomClearPass(),
            m_targets.bloomLoadPass(),
            m_targets.shadowMaskPass(),
            m_targets.depthResolvePass(),
            m_targets.decalPass(),
            m_targets.decalNormalPass(),
            m_targets.halfPass(),
            m_targets.skinPass(),
            m_targets.exposurePass(),
            m_targets.screenOcclusionPass()) ||
        !m_pipelines.createShadow(m_targets.shadowPass()))
    {
        return false;
    }
    m_pipelines.createAa(m_targets.aaPass());
    m_pipelines.createTaa(m_targets.bloomClearPass());
    m_pipelines.createMotion(m_targets.motionPass());
    m_pipelines.createMotionHull(m_targets.motionLoadPass());
    m_pipelines.createOutline(m_targets.outlinePass());
    m_pipelines.createMotionBlur(m_targets.halfPass());
    m_pipelines.createDepthOfField(m_targets.halfPass());
    m_pipelines.createIndirect(m_descriptors, m_targets.halfPass(), m_targets.bloomLoadPass());
    m_pipelines.createLightShafts(m_descriptors, m_targets.halfPairPass(), m_targets.bloomLoadPass());
    m_pipelines.createOverdraw(m_targets.overdrawPass());
    m_computeReady = m_compute.create(m_device, kMaxFrames);
    if (!m_computeReady)
    {
        logError("Vulkan: compute is not available; simulations on the GPU are off");
    }
    if (m_computeReady && !m_liquid.create(m_device, m_targets.transparentPass(), m_targets.shadowPass(), kMaxFrames))
    {
        logError("Vulkan: the liquid surface pass is not available; liquids will not draw");
    }
    if (m_computeReady && !m_virtual.create(
                              m_device, m_targets.geometryPass(), m_targets.motionPass(), m_targets.transparentPass(),
                              m_targets.outlineReady() ? m_targets.outlinePass() : VK_NULL_HANDLE, m_descriptors.materialLayout(), kMaxFrames))
    {
        logError("Vulkan: the virtual geometry pass is not available; virtual meshes draw the usual way");
    }
    if (!m_fog.create(m_device, m_targets.halfPass(), m_targets.transparentPass(), m_descriptors.frameLayout()))
    {
        logError("Reactive fog is unavailable on Vulkan; fog volumes will not draw");
    }

    Image white;
    white.width = 1;
    white.height = 1;
    white.format = PixelFormat::RGBA8Srgb;
    white.pixels = {255, 255, 255, 255};
    m_white = createTexture(white);

    Image flatNormal;
    flatNormal.width = 1;
    flatNormal.height = 1;
    flatNormal.format = PixelFormat::RGBA8Unorm;
    flatNormal.pixels = {128, 128, 255, 255};
    m_flatNormal = createTexture(flatNormal);

    m_transparentQuad = std::make_unique<Mesh>();
    makeUnitQuadMesh(*m_transparentQuad);
    Image sprite;
    makeSoftParticleImage(sprite);
    m_transparentSprite = createTexture(sprite);
    if (!m_white || !m_flatNormal || !m_transparentSprite)
    {
        return false;
    }
    m_gradeLut = createTexture(makeGradeLutImage(), GpuSamplerMode::ClampLinear);
    Texture* grade = m_gradeLut ? m_gradeLut.get() : m_white.get();
    if (!m_gradeLut)
    {
        logError("Color LUT is missing; tonemap stays ungraded");
    }
    // The strip that changes nothing: the scene grade's first table when it has only a
    // second one to cross to (Render/SceneGrade.h).
    m_neutralGradeLut = createTexture(makeNeutralGradeLut(16), GpuSamplerMode::ClampLinear);
    if (!m_descriptors.writeGrade(textureSampleView(grade)))
    {
        logError("Color LUT descriptor is missing; tonemap stays ungraded");
        return false;
    }
    // The lighting and reflection shaders read the sky binding whether or not the sky has a
    // picture, so it holds a blank cube from the start.
    {
        std::unique_ptr<GpuTexture> blank(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
        const std::uint8_t black[4 * 6] = {0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255,
                                           0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255};
        if (!blank || !blank->allocateCube(1, 1, black))
        {
            logError("Blank sky cube could not be made; the lighting pass has no sky binding");
            return false;
        }
        m_skyBlankCube = std::make_unique<Texture>(std::move(blank), PixelFormat::RGBA8Srgb);
        const VkImageView view = textureSampleView(m_skyBlankCube.get());
        for (uint32_t i = 0; i < kMaxFrames; ++i)
        {
            m_descriptors.writeSkyCube(i, view);
            m_skyCubeWritten[i] = view;
        }
    }
    return true;
}

void VulkanRenderSystem::syncSkyCube()
{
    if (!m_frameOpen || !m_skyBlankCube)
    {
        return;
    }
    Texture* cube = skyCube();
    VkImageView view = VK_NULL_HANDLE;
    if (cube && cube->gpu() && cube->gpu()->isCube())
    {
        view = textureSampleView(cube);
    }
    if (!view)
    {
        view = textureSampleView(m_skyBlankCube.get());
    }
    if (view && view != m_skyCubeWritten[m_frameIndex])
    {
        m_descriptors.writeSkyCube(m_frameIndex, view);
        m_skyCubeWritten[m_frameIndex] = view;
    }
}

std::unique_ptr<Texture> VulkanRenderSystem::createSkyCube(
    const SkyImageInfo& info,
    const std::uint8_t* pixels,
    std::size_t byteCount)
{
    if (!m_textureFactory || !pixels || info.size <= 0 || info.levels <= 0 ||
        byteCount < skyCubeBytes(info.size, info.levels))
    {
        return nullptr;
    }
    std::unique_ptr<GpuTexture> gpu(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
    if (!gpu || !gpu->allocateCube(info.size, info.levels, pixels))
    {
        return nullptr;
    }
    return std::make_unique<Texture>(std::move(gpu), PixelFormat::RGBA8Srgb);
}

bool VulkanRenderSystem::createFrames()
{
    VkCommandBufferAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc.commandPool = m_device.commandPool();
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = kMaxFrames;

    VkCommandBuffer commands[kMaxFrames]{};
    if (!vkCheck(vkAllocateCommandBuffers(m_device.device(), &alloc, commands), "vkAllocateCommandBuffers"))
    {
        return false;
    }

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(m_device.physicalDevice(), &properties);
    if (properties.limits.maxUniformBufferRange < sizeof(FrameUBO))
    {
        logError("Vulkan uniform buffer range is below the frame block size");
        return false;
    }
    std::uint32_t alignment = static_cast<std::uint32_t>(properties.limits.minUniformBufferOffsetAlignment);
    if (alignment < 1)
    {
        alignment = 1;
    }
    m_skinStride = skinPaletteStride(alignment);
    const std::size_t skinBytes = static_cast<std::size_t>(kMaxSkinDraws) * m_skinStride;
    const SkinPaletteBlock emptyPalette{};

    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        m_frames[i].commandBuffer = commands[i];

        VkSemaphoreCreateInfo semaphore{};
        semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (!vkCheck(vkCreateSemaphore(m_device.device(), &semaphore, nullptr, &m_frames[i].imageAvailable), "vkCreateSemaphore") ||
            !vkCheck(vkCreateSemaphore(m_device.device(), &semaphore, nullptr, &m_frames[i].renderFinished), "vkCreateSemaphore"))
        {
            return false;
        }

        VkFenceCreateInfo fence{};
        fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (!vkCheck(vkCreateFence(m_device.device(), &fence, nullptr, &m_frames[i].inFlight), "vkCreateFence"))
        {
            return false;
        }

        m_frames[i].ubo.reset(m_bufferFactory->create(GpuBufferUsage::Uniform, GpuBufferAccess::Dynamic));
        if (!m_frames[i].ubo || !m_frames[i].ubo->allocate(sizeof(FrameUBO)))
        {
            return false;
        }
        m_frames[i].clusters.reset(m_bufferFactory->create(GpuBufferUsage::Uniform, GpuBufferAccess::Dynamic));
        if (!m_frames[i].clusters ||
            !m_frames[i].clusters->allocate(sizeof(std::uint32_t) * static_cast<std::size_t>(kClusterMaxWords)))
        {
            return false;
        }

        m_frames[i].skin.reset(m_bufferFactory->create(GpuBufferUsage::Uniform, GpuBufferAccess::Dynamic));
        m_frames[i].skinCursor = 1;
        if (!m_frames[i].skin || !m_frames[i].skin->allocate(skinBytes))
        {
            return false;
        }
        m_frames[i].skin->write(&emptyPalette, sizeof(emptyPalette), 0);

        m_frames[i].instances.reset(m_bufferFactory->create(GpuBufferUsage::Vertex, GpuBufferAccess::Dynamic));
        m_frames[i].instanceCursor = 1;
        if (!m_frames[i].instances ||
            !m_frames[i].instances->allocate(sizeof(InstanceRecord) * static_cast<std::size_t>(kMaxFrameInstances)))
        {
            return false;
        }
        const Matrix4 identity = Matrix4::identity();
        m_frames[i].instances->write(&identity, sizeof(identity), 0);
    }
    return true;
}

bool VulkanRenderSystem::recreateSwapchain(int width, int height)
{
    if (!m_device.device() || !m_window)
    {
        return false;
    }
    // An image kept from a frame that was not presented goes with the old swapchain.
    m_imageHeld = false;

    SDL_Vulkan_GetDrawableSize(m_window->native(), &width, &height);
    if (width <= 0 || height <= 0)
    {
        return false;
    }

    m_device.waitIdle("vkDeviceWaitIdle(swapchain)");
    m_targets.destroyTargets(m_device.device());
    m_normalCopyImage.fill(VK_NULL_HANDLE);
    for (TemporalHistory& history : m_temporal)
    {
        history.prevViewProj = Matrix4::identity();
        history.valid = false;
        history.write = 0;
    }
    m_taaValid = false;
    m_taaWrite = 0;
    for (auto& worlds : m_motionWorld)
    {
        worlds.clear();
    }
    m_presentedWorld.clear();
    for (auto& poses : m_motionPoses)
    {
        poses.clear();
    }
    m_presentedPoses.clear();
    m_presentedViewProj = Matrix4::identity();
    m_presentedValid = false;
    m_motionDraws.clear();
    m_shutterDraws.clear();
    if (!m_swapchain.recreate(static_cast<uint32_t>(width), static_cast<uint32_t>(height)))
    {
        return false;
    }
    m_renderExtent = wantedRenderExtent();
    if (!m_targets.createTargets(m_device, *m_textureFactory, m_renderExtent.width, m_renderExtent.height))
    {
        return false;
    }
    m_descriptors.writeGBuffer(m_targets);
    m_descriptors.writeBloom(m_targets);
    // Not a reason to stop here, with the targets made and the present pipelines not: a
    // frame whose fog picture cannot be made at the new size keeps the one it had and draws
    // without the march until one can be.
    ensureFogPictures();
    return m_pipelines.recreatePresent(m_swapchain.renderPass());
}

bool VulkanRenderSystem::makeFogPicture(uint32_t frame)
{
    if (frame >= kMaxFrames || !m_textureFactory || !m_device.device())
    {
        return false;
    }
    // Half the lit picture, as the march's own target is.
    const int width = halfExtent(static_cast<int>(m_renderExtent.width));
    const int height = halfExtent(static_cast<int>(m_renderExtent.height));
    // The new one first: the one the frame has stays its own, in its set and in the march's
    // framebuffer, until there is another to take its place.
    std::unique_ptr<GpuTexture> gpu(m_textureFactory->create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
    if (!gpu || !gpu->allocate(width, height, GpuTextureFormat::RGBA16F, nullptr, GpuSamplerMode::ClampNearest))
    {
        return false;
    }
    std::unique_ptr<Texture> made = std::make_unique<Texture>(std::move(gpu), PixelFormat::RGBA8Unorm);
    auto* target = static_cast<VulkanGpuTexture*>(made->gpu());
    if (!target || !target->view())
    {
        return false;
    }
    // The march's framebuffer holds the old one.
    if (m_shaftsFb[frame])
    {
        vkDestroyFramebuffer(m_device.device(), m_shaftsFb[frame], nullptr);
        m_shaftsFb[frame] = VK_NULL_HANDLE;
    }
    if (m_shaftsFog[frame])
    {
        forgetTexture(m_shaftsFog[frame].get());
    }
    m_shaftsFog[frame] = std::move(made);
    m_shaftsFogReadable[frame] = false;
    m_descriptors.writeFrameFogPicture(frame, target->view());
    return true;
}

bool VulkanRenderSystem::ensureFogPictures()
{
    // Called with the device idle: the frame sets are written here.
    if (!m_textureFactory || !m_device.device())
    {
        return false;
    }
    const int width = halfExtent(static_cast<int>(m_renderExtent.width));
    const int height = halfExtent(static_cast<int>(m_renderExtent.height));
    bool every = true;
    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        Texture* current = m_shaftsFog[i].get();
        m_shaftsFogStale[i] = false;
        m_shaftsFogRetry[i] = 0;
        if ((current && current->width() == width && current->height() == height) || makeFogPicture(i))
        {
            continue;
        }
        // None of this size could be made. A frame that has one of another size keeps it:
        // its set still names a picture, the march wants one of its own size
        // (ensureShaftTargets) and is left out, so the scene draws without the shafts and
        // its fog without the shade and the lamps' light, and beginFrame asks again. A
        // frame that has none at all has nothing to put in its set.
        m_shaftsFogStale[i] = current != nullptr;
        every = every && current != nullptr;
        if (!m_shaftsFogLogged)
        {
            m_shaftsFogLogged = true;
            logError("Vulkan: the fog's picture could not be made at %dx%d; the scene draws without light shafts and the fog's shade for now", width, height);
        }
    }
    return every;
}

void VulkanRenderSystem::resize(int width, int height)
{
    int drawableW = width;
    int drawableH = height;
    if (m_window && m_window->native())
    {
        SDL_Vulkan_GetDrawableSize(m_window->native(), &drawableW, &drawableH);
    }
    if (drawableW <= 0 || drawableH <= 0)
    {
        return;
    }
    if (m_swapchain.handle() &&
        static_cast<uint32_t>(drawableW) == m_swapchain.extent().width &&
        static_cast<uint32_t>(drawableH) == m_swapchain.extent().height)
    {
        return;
    }

    if (!recreateSwapchain(drawableW, drawableH))
    {
        m_needsResize = true;
        logError("Failed to resize Vulkan swapchain");
        return;
    }
    m_needsResize = false;
    if (m_window)
    {
        m_window->setSize(static_cast<int>(m_swapchain.extent().width), static_cast<int>(m_swapchain.extent().height));
    }
}

void VulkanRenderSystem::beginFrame()
{
    m_frameUboWritten = false;
    resetFrameDrawStats();
    tickTime();
    m_frameUbo.lightCount[1] = time();
    m_frameUbo.lightCount[2] = -1.f;
    if (m_frameOpen)
    {
        return;
    }
    m_fog.resetFrame();
    m_liquidDraws.clear();

    if (m_needsResize)
    {
        if (!recreateSwapchain(0, 0))
        {
            return;
        }
        m_needsResize = false;
    }
    if (m_swapchain.handle())
    {
        // The render scale or the anti-aliasing mode changed since the last frame: the
        // targets take the new size. It is rare, so it goes the way a resize does.
        const VkExtent2D wanted = wantedRenderExtent();
        if (wanted.width != m_renderExtent.width || wanted.height != m_renderExtent.height)
        {
            if (!recreateSwapchain(0, 0))
            {
                return;
            }
        }
    }

    // The global shadow quality changed: the atlas is made again at its size, and every map
    // drawn anew. It is rare, so the GPU finishes first, as it does for a resize.
    if (m_shadowAtlas.quality() != shadowQuality())
    {
        m_device.waitIdle("vkDeviceWaitIdle(shadow quality)");
        m_shadowAtlas.setQuality(shadowQuality());
        if (m_targets.createShadows(m_device, m_shadowAtlas.layout().width, m_shadowAtlas.layout().height))
        {
            m_descriptors.writeShadow(m_targets.shadowAtlasView());
        }
        m_shadowHistoryValid = false;
    }

    if (m_hiddenFrame)
    {
        // Another camera's frame: the last slot, with nothing in it from the frames before.
        m_frameIndex = kMaxFrames - 1;
        m_temporal[m_frameIndex].valid = false;
        m_indirectValid[m_frameIndex] = false;
        m_motionWorld[m_frameIndex].clear();
    }
    else if (m_sideFrames > 0)
    {
        m_frameIndex = 0;
    }
    Frame& frame = m_frames[m_frameIndex];
    noteCpuFenceBegin();
    const VkResult waited = vkWaitForFences(m_device.device(), 1, &frame.inFlight, VK_TRUE, kGpuWaitNs);
    if (waited != VK_SUCCESS)
    {
        gpuLost("vkWaitForFences(frame)", static_cast<int>(waited));
    }
    noteCpuFenceEnd();
    // This frame's command buffer is done. Sets retired into it can return to the pool.
    m_descriptors.recycleFrame(m_frameIndex);
    m_device.collectRetiredImages();
    // A fog picture that could not be made at the targets' size (ensureFogPictures) is asked
    // for again now and then. Nothing in flight reads this frame's set or its picture: its
    // commands are done, and the other frame has its own. Each frame counts its own turns:
    // with one count for all, the turn to ask would always fall on the same frame.
    if (m_shaftsFogStale[m_frameIndex] && (++m_shaftsFogRetry[m_frameIndex] % (kFogPictureRetryFrames / kMaxFrames)) == 0u &&
        makeFogPicture(m_frameIndex))
    {
        m_shaftsFogStale[m_frameIndex] = false;
        if (std::none_of(m_shaftsFogStale.begin(), m_shaftsFogStale.end(), [](bool stale) { return stale; }))
        {
            logInfo("Vulkan: the fog's picture is made again; light shafts and the fog's shade are back");
            // Said again the next time it happens.
            m_shaftsFogLogged = false;
        }
    }
    m_device.tickPipelineCache();
    m_compute.beginFrame(m_frameIndex);
    // What the other slots read back is taken as soon as their work is done, not when their
    // turn comes: after a frame that is not shown the shown ones keep to one slot, and the
    // other's turn is long in coming.
    for (uint32_t other = 0; other < kMaxFrames; ++other)
    {
        if (other != m_frameIndex && m_frames[other].inFlight != VK_NULL_HANDLE &&
            vkGetFenceStatus(m_device.device(), m_frames[other].inFlight) == VK_SUCCESS)
        {
            m_compute.collectReadbacks(other);
        }
    }
    frame.skinCursor = 1;
    frame.instanceCursor = 1;
    m_skinJobs.clear();
    m_pendingMeshes.clear();
    m_meshBatchOpen = false;
    m_meshCommit = false;
    for (WorkerCommands& worker : frame.workers)
    {
        // Every buffer of the pool goes back to it: the frame that used them is done.
        if (worker.pool && worker.used > 0)
        {
            vkResetCommandPool(m_device.device(), worker.pool, 0);
        }
        worker.used = 0;
    }
    m_occlusion.beginFrame();
    collectOcclusionResults();
    collectGpuStampResults();

    if (!m_swapchain.handle())
    {
        return;
    }

    // The frame before this one was drawn and not presented: its image is still this
    // renderer's, and this frame is drawn into it.
    m_imageWasHeld = m_imageHeld;
    m_imageHeld = false;
    VkResult acquired = VK_SUCCESS;
    if (!m_imageWasHeld)
    {
        noteCpuPresentBegin();
        acquired = vkAcquireNextImageKHR(
            m_device.device(),
            m_swapchain.handle(),
            kGpuWaitNs,
            frame.imageAvailable,
            VK_NULL_HANDLE,
            &m_imageIndex);
        noteCpuPresentEnd();
    }
    if (acquired == VK_ERROR_DEVICE_LOST || acquired == VK_TIMEOUT)
    {
        gpuLost("vkAcquireNextImageKHR", static_cast<int>(acquired));
    }
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
    {
        if (!recreateSwapchain(0, 0))
        {
            m_needsResize = true;
        }
        return;
    }
    if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR)
    {
        logError("vkAcquireNextImageKHR failed (%d)", static_cast<int>(acquired));
        return;
    }
    // SUBOPTIMAL: image is acquired — finish this frame, recreate after present.
    if (acquired == VK_SUBOPTIMAL_KHR)
    {
        m_needsResize = true;
    }

    noteCpuRecordStart();
    vkResetFences(m_device.device(), 1, &frame.inFlight);
    vkResetCommandBuffer(frame.commandBuffer, 0);

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vkBeginCommandBuffer(frame.commandBuffer, &begin);
    m_swapchainColorReady = false;
    if (ensureOcclusionPools() && frame.occlusion)
    {
        vkCmdResetQueryPool(frame.commandBuffer, frame.occlusion, 0, kMaxOcclusionQueries);
    }
    frame.gpuStampMask = 0;
    if (ensureGpuStampPools() && frame.gpuStamp)
    {
        vkCmdResetQueryPool(frame.commandBuffer, frame.gpuStamp, 0, kGpuStampCount);
        writeGpuStamp(kGpuStampStart);
    }

    m_instancedDraws.clear();
    m_opaqueDraws.clear();
    m_framePoses.clear();
    m_outlineDraws.clear();
    m_overdrawDraws.clear();
    m_outlineMasked = false;
    m_decalDraws.clear();
    m_skinQueued = false;
    m_occlusionRequests.clear();
    m_shadowDraws.clear();
    m_transparentDraws.clear();
    m_uiDraws.clear();
    m_uiFxPending = false;
    if (m_meshes)
    {
        m_meshes->beginFrame(m_frameIndex);
    }
    recordDynamicUploads(frame.commandBuffer);
    // The fog's own picture is in this frame's set, and a transparent shader that declares
    // it may draw before any march has written it: brought once to the layout a shader
    // reads it in. What it holds until a march writes it is not read: the frame block says
    // the frame has no picture. The march leaves it in that layout after that.
    if (!m_shaftsFogReadable[m_frameIndex] && m_shaftsFog[m_frameIndex])
    {
        auto* picture = static_cast<VulkanGpuTexture*>(m_shaftsFog[m_frameIndex]->gpu());
        if (picture && picture->image())
        {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = picture->image();
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.layerCount = 1;
            barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcAccessMask = 0;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(
                frame.commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                &barrier);
            m_shaftsFogReadable[m_frameIndex] = true;
        }
    }
    m_frameOpen = true;
}

std::unique_ptr<Texture> VulkanRenderSystem::createDynamicTexture(int width, int height)
{
    std::unique_ptr<Texture> texture = RenderSystem::createDynamicTexture(width, height);
    if (!texture || !m_device.device())
    {
        return texture;
    }
    DynamicUpload upload;
    const VkDeviceSize size = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4u;
    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        VkBufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = size;
        info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo mapped{};
        if (!vkCheck(
                vmaCreateBuffer(
                    m_device.allocator(), &info, &allocInfo, &upload.staging[i], &upload.allocation[i], &mapped),
                "vmaCreateBuffer(dynamic texture)"))
        {
            retireDynamicUpload(upload, true);
            forgetTexture(texture.get());
            return nullptr;
        }
        upload.mapped[i] = mapped.pMappedData;
    }
    m_dynamicUploads.emplace(texture.get(), std::move(upload));
    return texture;
}

bool VulkanRenderSystem::updateTexture(Texture* texture, const void* pixels)
{
    auto it = texture && pixels ? m_dynamicUploads.find(texture) : m_dynamicUploads.end();
    if (it == m_dynamicUploads.end())
    {
        return RenderSystem::updateTexture(texture, pixels);
    }
    const std::size_t bytes =
        static_cast<std::size_t>(texture->width()) * static_cast<std::size_t>(texture->height()) * 4u;
    it->second.pixels.resize(bytes);
    std::memcpy(it->second.pixels.data(), pixels, bytes);
    it->second.pending = true;
    return true;
}

void VulkanRenderSystem::recordDynamicUploads(VkCommandBuffer commandBuffer)
{
    for (auto it = m_retiredStaging.begin(); it != m_retiredStaging.end();)
    {
        if (it->framesLeft == 0)
        {
            vmaDestroyBuffer(m_device.allocator(), it->buffer, it->allocation);
            it = m_retiredStaging.erase(it);
        }
        else
        {
            --it->framesLeft;
            ++it;
        }
    }
    for (auto& [texture, upload] : m_dynamicUploads)
    {
        auto* gpu = texture ? static_cast<VulkanGpuTexture*>(texture->gpu()) : nullptr;
        if (!upload.pending || !gpu || !gpu->image() || !upload.mapped[m_frameIndex])
        {
            continue;
        }
        upload.pending = false;
        // This frame's fence was waited in beginFrame: the copy made from this buffer
        // kMaxFrames frames ago is done.
        std::memcpy(upload.mapped[m_frameIndex], upload.pixels.data(), upload.pixels.size());

        VkImageMemoryBarrier toCopy{};
        toCopy.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toCopy.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toCopy.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toCopy.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toCopy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toCopy.image = gpu->image();
        toCopy.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        toCopy.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        toCopy.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        // The previous frame may still sample it, in any shader.
        const VkPipelineStageFlags readers = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        vkCmdPipelineBarrier(
            commandBuffer, readers, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toCopy);

        VkBufferImageCopy copy{};
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.layerCount = 1;
        copy.imageExtent = {static_cast<uint32_t>(texture->width()), static_cast<uint32_t>(texture->height()), 1};
        vkCmdCopyBufferToImage(
            commandBuffer, upload.staging[m_frameIndex], gpu->image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

        VkImageMemoryBarrier toRead = toCopy;
        toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(
            commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, readers, 0, 0, nullptr, 0, nullptr, 1, &toRead);
    }
}

void VulkanRenderSystem::retireDynamicUpload(DynamicUpload& upload, bool now)
{
    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        if (!upload.staging[i])
        {
            continue;
        }
        if (now)
        {
            vmaDestroyBuffer(m_device.allocator(), upload.staging[i], upload.allocation[i]);
        }
        else
        {
            m_retiredStaging.push_back({upload.staging[i], upload.allocation[i], kMaxFrames + 1});
        }
        upload.staging[i] = VK_NULL_HANDLE;
        upload.allocation[i] = VK_NULL_HANDLE;
        upload.mapped[i] = nullptr;
    }
}

void VulkanRenderSystem::setViewProjection(const Matrix4& view, const Matrix4& projection)
{
    m_view = view;
    // Frustum planes use OpenGL clip z. The Vulkan remap would move the near and far planes.
    m_frustum = extractFrustum(projection * view);
    m_hasFrustum = true;
    // A camera that draws to its far plane: the far plane takes a depth over the one the
    // passes take for nothing drawn. The frustum above keeps the far plane where it is.
    m_projection = glClipToVulkan(drawToFarPlane() ? drawnToFarPlane(projection) : projection);
    m_viewProjPlain = m_projection * m_view;
    m_invViewProjPlain = m_viewProjPlain.inverse();
    m_taaJitterNdc[0] = 0.f;
    m_taaJitterNdc[1] = 0.f;
    const VkExtent2D extent = m_renderExtent;
    if (taaActive() && extent.width > 0 && extent.height > 0)
    {
        // The whole frame takes the shifted projection: the G-buffer, every pass that draws
        // over it, and every pass that rebuilds a position from its depth. Only the resolve,
        // the motion pass and the outline mask know the shift is there.
        float x = 0.f;
        float y = 0.f;
        // In pixels of the scene, which a render scale makes fewer than the picture's.
        taaJitterPixels(m_taaFrame, taaJitterCount(activeRenderScale()), x, y);
        m_taaJitterNdc[0] = 2.f * x / static_cast<float>(extent.width);
        m_taaJitterNdc[1] = 2.f * y / static_cast<float>(extent.height);
        m_projection = jitteredClip(m_projection, m_taaJitterNdc[0], m_taaJitterNdc[1]);
    }
    const Matrix4 inv = (m_projection * m_view).inverse();
    std::memcpy(m_frameUbo.invViewProj, inv.m, sizeof(inv.m));
}

float VulkanRenderSystem::activeRenderScale() const
{
    // Only temporal anti-aliasing can bring a smaller frame up to the picture.
    return antiAliasing() == AntiAliasing::Taa && !m_taaBroken ? renderScale() : 1.f;
}

VkExtent2D VulkanRenderSystem::wantedRenderExtent() const
{
    const VkExtent2D output = m_swapchain.extent();
    int width = static_cast<int>(output.width);
    int height = static_cast<int>(output.height);
    scaledRenderSize(static_cast<int>(output.width), static_cast<int>(output.height), activeRenderScale(), width, height);
    return {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
}

bool VulkanRenderSystem::taaActive() const
{
    // The debug views skip the tonemap, and with it the resolve: a jittered frame would
    // only shake.
    // Nor does a frame that is not shown take part: the history is the shown camera's.
    return antiAliasing() == AntiAliasing::Taa && !m_taaBroken && !m_hiddenFrame && !debugGBuffer() && !debugOverdraw() &&
           m_pipelines.taaResolve() && m_pipelines.taaPresent() && m_pipelines.tonemapAa() && m_targets.aaReady() &&
           m_targets.bloomClearPass();
}

void VulkanRenderSystem::setCameraPosition(const vector3& position)
{
    m_cameraPos = position;
    m_frameUbo.viewPos[0] = position.x;
    m_frameUbo.viewPos[1] = position.y;
    m_frameUbo.viewPos[2] = position.z;
}

void VulkanRenderSystem::setLights(const LightData* lights, std::uint32_t count)
{
    count = std::min(count, static_cast<std::uint32_t>(kMaxLights));
    recordLightCount(count);
    m_frameUbo.lightCount[0] = static_cast<float>(count);
    m_frameUbo.ambient[0] = ambient().x;
    m_frameUbo.ambient[1] = ambient().y;
    m_frameUbo.ambient[2] = ambient().z;
    m_frameUbo.background[0] = clearColor().x;
    m_frameUbo.background[1] = clearColor().y;
    m_frameUbo.background[2] = clearColor().z;
    {
        // The first directional light of this frame is the sun of the sky.
        SkyBlock skyBlock = buildSkyBlock(sky(), lights, static_cast<int>(count));
        const Texture* cube = skyCube();
        const bool picture = cube && cube->gpu() && cube->gpu()->isCube();
        fillSkyImage(
            skyBlock,
            sky(),
            picture ? &skyImage() : nullptr,
            picture ? skyViewLevel(skyImage().size, m_projection.m, static_cast<int>(m_renderExtent.height)) : 0.f);
        std::memcpy(m_frameUbo.sky, skyBlock.v, sizeof(m_frameUbo.sky));
        // The scene's fog takes its colour from the same sky. The scene sets the camera
        // before the lights.
        const FogBlock fogBlock = buildFogBlock(
            fog(), skyBlock, lights, static_cast<int>(count), m_cameraPos, fogForwardFromView(m_view.m));
        std::memcpy(m_frameUbo.fog, fogBlock.v, sizeof(m_frameUbo.fog));
    }
    {
        // One block for the style in use: Watercolor comic, Pencil comic, the two Comic
        // styles and Toon have their own settings.
        const StyleBlock styleBlock = visualStyleIsPainted(visualStyle())
            ? paintedStyleBlock(visualStyle(), watercolor(), pencil())
            : (visualStyleIsComic(visualStyle())
                   ? buildStyleBlock(comic())
                   : (visualStyle() == VisualStyleId::Toon ? buildStyleBlock(toon()) : buildStyleBlock(softToon())));
        std::memcpy(m_frameUbo.style, styleBlock.v, sizeof(m_frameUbo.style));
    }
    std::memset(m_frameUbo.lightPosType, 0, sizeof(m_frameUbo.lightPosType));
    std::memset(m_frameUbo.lightColorIntensity, 0, sizeof(m_frameUbo.lightColorIntensity));
    std::memset(m_frameUbo.lightDirRange, 0, sizeof(m_frameUbo.lightDirRange));
    std::memset(m_frameUbo.lightSpot, 0, sizeof(m_frameUbo.lightSpot));
    std::memset(m_frameUbo.lightShadow, 0, sizeof(m_frameUbo.lightShadow));

    constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const LightData& light = lights[i];
        m_frameUbo.lightPosType[i][0] = light.position.x;
        m_frameUbo.lightPosType[i][1] = light.position.y;
        m_frameUbo.lightPosType[i][2] = light.position.z;
        m_frameUbo.lightPosType[i][3] = static_cast<float>(static_cast<int>(light.type));
        m_frameUbo.lightColorIntensity[i][0] = light.color.x;
        m_frameUbo.lightColorIntensity[i][1] = light.color.y;
        m_frameUbo.lightColorIntensity[i][2] = light.color.z;
        m_frameUbo.lightColorIntensity[i][3] = light.intensity;
        m_frameUbo.lightDirRange[i][0] = light.direction.x;
        m_frameUbo.lightDirRange[i][1] = light.direction.y;
        m_frameUbo.lightDirRange[i][2] = light.direction.z;
        m_frameUbo.lightDirRange[i][3] = light.range;
        m_frameUbo.lightSpot[i][0] = std::cos(light.innerConeDegrees * kDegToRad);
        m_frameUbo.lightSpot[i][1] = std::cos(light.outerConeDegrees * kDegToRad);
        m_frameUbo.lightSpot[i][2] = light.castShadows ? 1.f : 0.f;
        m_frameUbo.lightSpot[i][3] = lightSunSpread(light);
        m_frameUbo.lightShadow[i][0] = light.shadowType == ShadowType::Soft ? 1.f : 0.f;
        m_frameUbo.lightShadow[i][1] = light.shadowStrength;
        m_frameUbo.lightShadow[i][2] = static_cast<float>(static_cast<int>(light.shadowQuality));
        m_lights[i] = light;
    }
    assignShadowCubeSlots(lights, static_cast<int>(count), m_shadowSlot, kMaxLights);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        // The slot, or -1: the shaders find the light's maps at slot * 6 + face.
        m_frameUbo.lightShadow[i][3] = static_cast<float>(m_shadowSlot[i]);
    }
    m_frameUbo.lightCount[2] = static_cast<float>(
        firstDirectionalShadowIndex(m_lights, static_cast<int>(count), m_shadowSlot, kMaxLights));
}

bool VulkanRenderSystem::beginWorkerUploads()
{
    if (!m_device.device())
    {
        return false;
    }
    m_device.beginWorkerUploads();
    return true;
}

void VulkanRenderSystem::endWorkerUploads()
{
    m_device.endWorkerUploads();
}

std::unique_ptr<Texture> VulkanRenderSystem::createTexture(const Image& image, GpuSamplerMode sampler)
{
    if (!m_textureFactory ||
        image.empty() ||
        static_cast<int>(image.pixels.size()) != image.width * image.height * Image::bytesPerPixel())
    {
        logError("createTexture: empty or malformed image");
        return nullptr;
    }

    std::unique_ptr<GpuTexture> gpu(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
    if (!gpu ||
        !gpu->allocate(
            image.width, image.height, gpuTextureFormatFromPixel(image.format), image.pixels.data(), sampler))
    {
        return nullptr;
    }

    return std::make_unique<Texture>(std::move(gpu), image.format);
}

bool VulkanRenderSystem::supportsCompressedTextures() const
{
    return m_device.textureCompressionBc();
}

std::unique_ptr<Texture> VulkanRenderSystem::createCompressedTexture(const CompressedImage& image)
{
    return createCompressedTextureWith(image, GpuSamplerMode::RepeatMipLinear);
}

std::unique_ptr<Texture> VulkanRenderSystem::createCompressedTextureWith(const CompressedImage& image, GpuSamplerMode sampler)
{
    if (!m_textureFactory || image.empty())
    {
        return nullptr;
    }
    std::unique_ptr<GpuTexture> gpu(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
    if (!gpu || !gpu->allocateCompressed(image, sampler))
    {
        return nullptr;
    }
    return std::make_unique<Texture>(std::move(gpu), image.srgb ? PixelFormat::RGBA8Srgb : PixelFormat::RGBA8Unorm);
}

void VulkanRenderSystem::waitIdle()
{
    if (!m_device.device())
    {
        return;
    }
    // The thread that loads a scene waits for nothing here and frees nothing. What it lets
    // go of was in no frame: its scene is not drawn until it is handed over. And the frames
    // are another thread's, which goes on submitting them: the retired images, freed below
    // as no longer read, are the ones a frame in flight may still be reading, and freeing
    // one of those loses the device.
    if (m_device.workerUploads())
    {
        return;
    }
    m_device.waitIdle("vkDeviceWaitIdle");
    // Nothing is in flight now, so retired textures can go at once.
    m_device.flushRetiredImages();
}

void VulkanRenderSystem::forgetMesh(const Mesh& mesh)
{
    if (m_meshes && m_meshes->holds(mesh.gpuId()))
    {
        // A frame in flight may still read its buffers.
        waitIdle();
        m_meshes->forget(mesh.gpuId());
    }
}

void VulkanRenderSystem::forgetTexture(Texture* texture)
{
    // On the thread that loads a scene the texture is one that scene made and no frame has
    // drawn: a load that failed is letting go of what it had read. Nothing below refers to
    // such a texture, and all of it is the frame thread's, which goes on drawing.
    if (m_device.workerUploads())
    {
        return;
    }
    // The scene that owned the grade's table is letting it go.
    if (texture && texture == colorGradeLut())
    {
        setColorGrade(nullptr, 0.f);
    }
    if (texture && texture == colorGradeBlendLut())
    {
        setColorGradeBlend(nullptr, 0.f, 0.f);
    }
    // Or its sky's picture. Every frame writes its sky binding again: a cube made later can
    // be given the view handle this one had.
    if (texture && texture == skyCube())
    {
        setSkyImage(nullptr, SkyImageInfo{});
        for (VkImageView& written : m_skyCubeWritten)
        {
            written = VK_NULL_HANDLE;
        }
    }
    // An open frame may have bound the set. Otherwise only the submitted frame can.
    const uint32_t bin = m_frameOpen ? m_frameIndex : m_lastSlot;
    m_descriptors.dropTexture(texture, bin);
    if (texture && texture == m_frameTarget)
    {
        // The frame that was to be put in it is no longer put anywhere.
        m_frameTarget = nullptr;
    }
    auto dynamic = texture ? m_dynamicUploads.find(texture) : m_dynamicUploads.end();
    if (dynamic != m_dynamicUploads.end())
    {
        retireDynamicUpload(dynamic->second, false);
        m_dynamicUploads.erase(dynamic);
    }
}

namespace
{
// Below these a job is done sooner on the frame thread than the pool wakes: waking it costs
// some tens of microseconds.
constexpr std::uint32_t kShadowKeyGrain = 1024;
constexpr std::size_t kShadowKeySpread = 8192;
constexpr std::uint64_t kShadowSpreadWork = 8192;
constexpr std::uint32_t kSkinJobGrain = 64;
constexpr std::uint32_t kMotionSpread = 2048;
constexpr std::uint32_t kMotionGrain = 512;
constexpr std::uint32_t kMeshPlanSpread = 1024;
constexpr std::uint32_t kMeshPlanGrain = 128;

// MH_JOB_SPREAD_ALL=1 sends every job to the pool whatever its size: a small test scene
// then goes through the same code as a heavy one. For tests and the validation layers.
bool spreadAll()
{
    static const bool all = [] {
        const char* text = std::getenv("MH_JOB_SPREAD_ALL");
        return text && text[0] == '1';
    }();
    return all;
}
} // namespace

void VulkanRenderSystem::drawMesh(
    const Mesh& mesh,
    const Material& material,
    const Matrix4& world,
    std::uint32_t indexOffset,
    std::uint32_t indexCount,
    const Matrix4* skinPalette,
    std::uint32_t skinCount,
    const void* motionObject,
    std::uint32_t motionSlot,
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
    if (!m_frameOpen)
    {
        return;
    }
    MeshDrawInput input;
    input.mesh = &mesh;
    input.material = &material;
    input.world = world;
    input.indexOffset = indexOffset;
    input.indexCount = indexCount;
    input.motionObject = motionObject;
    input.motionSlot = motionSlot;
    input.dissolve = dissolve;
    input.dissolveStyle = dissolveStyle;
    input.dissolveEdge = dissolveEdge;
    input.highlight = highlight;
    input.highlightColor = highlightColor;
    input.outline = outline;
    input.outlineColor = outlineColor;
    input.water = water;
    input.waterColor = waterColor;
    input.skinPalette = skinPalette;
    input.skinCount = skinCount;
    input.shadowOnly = m_shadowOnlyNext;
    input.shadowPush = m_shadowPushNext;
    if (m_meshBatchOpen && !m_meshCommit)
    {
        // Kept for flushMeshBatch, which plans the whole run on the pool.
        PendingMesh pending;
        pending.input = input;
        pending.skinPalette = skinPalette;
        pending.skinCount = skinCount;
        m_pendingMeshes.push_back(pending);
        return;
    }
    const MeshDrawView view = meshDrawView();
    commitMesh(input, planMeshDraw(input, view), view.viewProj, skinPalette, skinCount, false);
}

void VulkanRenderSystem::drawShadowCaster(
    const Mesh& mesh, const Material& material, const Matrix4& world, std::uint32_t indexOffset, std::uint32_t indexCount, float push,
    float dissolve, float dissolveStyle)
{
    m_shadowOnlyNext = true;
    m_shadowPushNext = std::max(push, 0.f);
    drawMesh(mesh, material, world, indexOffset, indexCount, nullptr, 0, nullptr, 0, dissolve, dissolveStyle);
    m_shadowOnlyNext = false;
    m_shadowPushNext = 0.f;
}

MeshDrawView VulkanRenderSystem::meshDrawView() const
{
    MeshDrawView view;
    // m_frustum keeps OpenGL clip z (see setViewProjection). The LOD and prepass tests only
    // read x, y and w, which the Vulkan z remap leaves unchanged.
    view.frustum = m_hasFrustum ? &m_frustum : nullptr;
    view.viewProj = m_projection * m_view;
    view.cameraPos = m_cameraPos;
    view.style = visualStyle();
    view.softToon = &softToon();
    return view;
}

void VulkanRenderSystem::beginGeometryPass()
{
    Frame& frame = m_frames[m_frameIndex];
    VkClearValue clears[3]{};
    clears[0].color = {{0.12f, 0.12f, 0.14f, 1.f}};
    clears[1].color = {{0.f, 0.f, 0.f, 0.f}};
    // A camera that draws to its far plane leaves out what is past it by the depth test
    // (kDrawnClearDepth). The pass begins before the scene names this frame's camera, so
    // the answer is the last frame's: a camera that changes its mind is a frame late.
    clears[2].depthStencil = {sceneClearDepth(drawToFarPlane()), 0};

    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.geometryPass();
    pass.framebuffer = m_targets.geometryFramebuffer(m_frameIndex);
    pass.renderArea.extent = m_renderExtent;
    pass.clearValueCount = 3;
    pass.pClearValues = clears;
    vkCmdBeginRenderPass(frame.commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport viewport{};
    viewport.x = 0.f;
    viewport.y = static_cast<float>(m_renderExtent.height);
    viewport.width = static_cast<float>(m_renderExtent.width);
    viewport.height = -static_cast<float>(m_renderExtent.height);
    viewport.minDepth = 0.f;
    viewport.maxDepth = 1.f;
    vkCmdSetViewport(frame.commandBuffer, 0, 1, &viewport);

    VkRect2D scissor{};
    scissor.extent = m_renderExtent;
    vkCmdSetScissor(frame.commandBuffer, 0, 1, &scissor);
}

// The frame's meshes are in the G-buffer: their depths go to the buffer the virtual geometry
// asked for (VirtualGeometryDraw::sceneDepth), its compute programs run, and the G-buffer's
// pass begins again over what it holds, for the virtual geometry's own draws.
void VulkanRenderSystem::splitGeometryPass(VkCommandBuffer commandBuffer)
{
    vkCmdEndRenderPass(commandBuffer);
    const VkImage depthImage = m_targets.depthImage(m_frameIndex);
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = depthImage;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    // The pass left it to be sampled.
    barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &barrier);
    // The depth alone, a float a pixel, in rows as long as the buffer has them.
    VkBufferImageCopy region{};
    region.bufferRowLength = m_virtualDraw.sceneDepthPitch;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = {m_renderExtent.width, m_renderExtent.height, 1};
    vkCmdCopyImageToBuffer(
        commandBuffer,
        depthImage,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        m_compute.buffer(m_virtualDraw.sceneDepth),
        1,
        &region);
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &barrier);
    // Its first barrier lets them read what the copy wrote.
    m_compute.recordAfterScene(commandBuffer, m_frameIndex);
    // What the first pass drew into the three attachments is done before the second takes
    // them: its dependency is the first pass's own, which waits for fragment shading alone.
    VkMemoryBarrier drawn{};
    drawn.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    drawn.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    drawn.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,
        1,
        &drawn,
        0,
        nullptr,
        0,
        nullptr);

    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.geometryLoadPass();
    pass.framebuffer = m_targets.geometryFramebuffer(m_frameIndex);
    pass.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{};
    viewport.x = 0.f;
    viewport.y = static_cast<float>(m_renderExtent.height);
    viewport.width = static_cast<float>(m_renderExtent.width);
    viewport.height = -static_cast<float>(m_renderExtent.height);
    viewport.minDepth = 0.f;
    viewport.maxDepth = 1.f;
    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
    VkRect2D scissor{};
    scissor.extent = m_renderExtent;
    vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
}

void VulkanRenderSystem::drawMeshInstances(const Mesh& mesh, const Material& material, const InstancedMeshDraw& run)
{
    // Instance 0 is a single draw on the push constants: a run starts at 1 or later.
    if (!m_frameOpen || !m_computeReady || run.count == 0 || run.firstRecord == 0 || mesh.indexCount() == 0 ||
        !m_compute.buffer(run.instances))
    {
        return;
    }
    // The shader and the textures drawMesh would pick for this material under this style.
    MeshDrawInput input;
    input.mesh = &mesh;
    input.material = &material;
    input.indexCount = mesh.indexCount();
    const MeshDrawView view = meshDrawView();
    const MeshDrawPlan plan = planMeshDraw(input, view);
    if (plan.route != MeshRoute::Surface || !plan.shaderName)
    {
        return;
    }
    Texture* albedo = material.albedo() ? material.albedo() : m_white.get();
    Texture* normal = material.normal() ? material.normal() : m_flatNormal.get();
    Texture* metallic = material.metallicMap() ? material.metallicMap() : scalarTexture(material.metallic());
    Texture* roughness = material.roughnessMap() ? material.roughnessMap() : scalarTexture(material.roughness());
    Texture* faceMask = material.faceMaskMap() ? material.faceMaskMap() : m_white.get();
    InstancedDraw draw;
    draw.mesh = &mesh;
    draw.textures = m_descriptors.materialSet(albedo, normal, metallic, roughness, faceMask);
    draw.pipeline = m_pipelines.geometry(plan.shaderName, material.doubleSided());
    if (!draw.textures || !draw.pipeline)
    {
        return;
    }
    // Every copy takes its matrices from its record (instance.inc.glsl): these two are
    // what the records are multiplied by.
    draw.push.mvp = view.viewProj;
    draw.push.model = Matrix4::identity();
    draw.push.color[0] = material.albedoColor().x;
    draw.push.color[1] = material.albedoColor().y;
    draw.push.color[2] = material.albedoColor().z;
    draw.push.color[3] = material.alphaCutoff();
    draw.push.styleMetallic = material.metallic();
    draw.push.styleRoughness = material.roughness();
    if (!plan.terrainShader && !material.terrainLayersActive())
    {
        // A Toon shader reads terrain0 and terrain1 as the face shade (FaceShade.h): the
        // terrain's defaults would turn it on. The copies of a run have no face shade, as in
        // the other renderers.
        std::memset(draw.push.terrain0, 0, sizeof(draw.push.terrain0));
        std::memset(draw.push.terrain1, 0, sizeof(draw.push.terrain1));
    }
    if (visualStyleIsPainted(view.style))
    {
        // Those styles keep, where the others keep a material scalar, the object's key and
        // the surface the scene picked (watercolor_surface.glsl): one key for the run, as in
        // the other renderers. Without it the copies would be drawn with no surface filter.
        draw.push.styleMetallic =
            paintedSurfaceCode(view.style, watercolorObjectKey(&mesh, Matrix4::identity()), watercolor(), pencil());
    }
    draw.run = run;
    draw.run.indirect = m_compute.buffer(run.indirect) ? run.indirect : 0;
    if (draw.run.indexCount == 0)
    {
        draw.run.indexOffset = 0;
        draw.run.indexCount = mesh.indexCount();
    }
    // The one pose of the run, in the frame's ring like any skinned draw's.
    draw.skinOffset = run.skinPalette && run.skinCount > 0 && mesh.hasSkin() ? uploadSkin(run.skinPalette, run.skinCount) : 0;
    draw.run.skinPalette = nullptr;
    m_instancedDraws.push_back(draw);
}

bool VulkanRenderSystem::virtualGeometryTarget(VirtualGeometryTarget& out) const
{
    if (!m_computeReady || !m_virtual.ready() || m_renderExtent.width == 0 || m_renderExtent.height == 0)
    {
        return false;
    }
    out.width = static_cast<int>(m_renderExtent.width);
    out.height = static_cast<int>(m_renderExtent.height);
    out.rowsUp = 1.f;
    // Rows go down the picture, so a triangle that winds counter-clockwise in the view,
    // which is the side a mesh faces, has a negative area in pixels.
    out.frontSign = -1.f;
    out.nearestIsLargest = true;
    // The w of a point on the near side, where the depth is 1: for a view in perspective w
    // is the distance along the view. A view with none has a w of 1 everywhere.
    const float* p = m_projection.m;
    out.nearW = 0.f;
    if (std::fabs(p[11]) > 1.0e-6f && std::fabs(p[11] - p[10]) > 1.0e-12f)
    {
        const float z = p[14] / (p[11] - p[10]);
        out.nearW = std::fabs(p[11] * z + p[15]);
    }
    out.pixelScale = 0.5f * static_cast<float>(m_renderExtent.height) * std::fabs(p[5]);
    // MH_VIRTUAL_SPLIT=<pixels> moves where the rasterizer takes over; 0 leaves every
    // cluster to compute.
    static const int split = []() {
        const char* asked = std::getenv("MH_VIRTUAL_SPLIT");
        return asked ? std::clamp(std::atoi(asked), 0, 4096) : 12;
    }();
    out.hardwareSide = split;
    out.subpixelSteps = m_virtual.subpixelSteps();
    // The frame can stop after its meshes and hand their depths over (splitGeometryPass).
    out.sceneDepth = m_targets.geometryLoadPass() != VK_NULL_HANDLE;
    const Matrix4 clip = m_projection * m_view;
    std::memcpy(out.clip, clip.m, sizeof(out.clip));
    // The histories the motion pass writes against (collectMotion): under temporal
    // anti-aliasing the frame shown last, otherwise this slot's own last frame, which is as
    // many shown frames back as it was drawn: as many as there are slots while they take
    // turns, one while the shown frames keep to a slot (m_sideFrames). A frame that is not
    // shown is another camera's: it has no history, and nothing is streaked in it.
    out.side = m_hiddenFrame;
    if (m_virtual.motionReady() && m_targets.motionReady() && !m_hiddenFrame)
    {
        const bool taa = taaActive();
        const std::uint64_t since = m_shownFrames + 1 - m_slotShown[m_frameIndex];
        out.history = taa ? m_presentedValid : (m_temporal[m_frameIndex].valid && m_slotShown[m_frameIndex] != 0);
        out.historyAge = taa ? 1 : static_cast<int>(std::min<std::uint64_t>(since, 1000));
        const Matrix4 history =
            jitteredClip(taa ? m_presentedViewProj : m_temporal[m_frameIndex].prevViewProj, m_taaJitterNdc[0], m_taaJitterNdc[1]);
        std::memcpy(out.historyClip, history.m, sizeof(out.historyClip));
        out.shutter = m_presentedValid;
        const Matrix4 shutter = jitteredClip(m_presentedViewProj, m_taaJitterNdc[0], m_taaJitterNdc[1]);
        std::memcpy(out.shutterClip, shutter.m, sizeof(out.shutterClip));
    }
    return true;
}

void VulkanRenderSystem::drawVirtualGeometry(const VirtualGeometryDraw& draw)
{
    if (!m_frameOpen || !m_virtual.ready() || draw.materialCount == 0 || !draw.materials ||
        draw.width != static_cast<int>(m_renderExtent.width) || draw.height != static_cast<int>(m_renderExtent.height))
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

// The buffers and the parameters of virtual_overlay.vert: what is 10 for the highlights and
// the dissolves' edges, 4 for the outlines' mask.
void VulkanRenderSystem::pushVirtualOverlay(VkCommandBuffer commandBuffer, float what)
{
    m_virtual.bind(commandBuffer, m_frameIndex);
    VulkanVirtualGeometry::Push push{};
    push.params[0] = what;
    // The outline's mask (4) is drawn without the frame's jitter, as a mesh's.
    if (what < 5.f)
    {
        push.params[1] = m_taaJitterNdc[0];
        push.params[2] = m_taaJitterNdc[1];
    }
    push.params[3] = 1.f;
    push.size[0] = static_cast<float>(m_virtualDraw.width);
    push.size[1] = static_cast<float>(m_virtualDraw.height);
    push.size[2] = 1.f;
    push.size[3] = static_cast<float>(m_virtualDraw.hardwareFirst);
    vkCmdPushConstants(commandBuffer, m_virtual.layout(), VulkanVirtualGeometry::kPushStages, 0, sizeof(push), &push);
}

void VulkanRenderSystem::drawVirtual(VkCommandBuffer commandBuffer)
{
    m_virtualMotionReady = false;
    m_virtualOverlay = false;
    m_virtualOutline = false;
    if (!m_virtualPending)
    {
        return;
    }
    m_virtualPending = false;
    const VkBuffer buffers[7] = {
        m_compute.buffer(m_virtualDraw.vertices), m_compute.buffer(m_virtualDraw.clusters), m_compute.buffer(m_virtualDraw.links),
        m_compute.buffer(m_virtualDraw.instances), m_compute.buffer(m_virtualDraw.visible), m_compute.buffer(m_virtualDraw.depth),
        m_compute.buffer(m_virtualDraw.ids)};
    if (!m_virtual.begin(commandBuffer, m_frameIndex, buffers))
    {
        return;
    }
    m_virtualMotionReady = m_virtualDraw.motion && m_virtual.motionReady();
    m_virtualOverlay = m_virtualDraw.overlays && m_virtual.overlayReady();
    m_virtualOutline = m_virtualDraw.outlines && m_virtual.maskReady();
    for (const VirtualGeometryMaterial& entry : m_virtualMaterials)
    {
        if (!entry.material)
        {
            continue;
        }
        const Material& material = *entry.material;
        // What the G-buffer shader of this material under this style puts beside the
        // albedo and the normal (gbuffer.frag, gbuffer_disney.frag, gbuffer_toon.frag).
        // One rule for every renderer (visualStyleSurfaceMode). The skin's mark is a stencil
        // bit here, which a virtual mesh does not set: its skin is packed as Disney's.
        const char* styled = visualStyleGeometryShader(visualStyle());
        bool readNormal = true;
        const int surfaceMode = visualStyleSurfaceMode(styled ? styled : material.shader().c_str(), &readNormal);
        const float mode = static_cast<float>(surfaceMode == 3 ? 1 : surfaceMode);
        Texture* albedo = material.albedo() ? material.albedo() : m_white.get();
        Texture* normal = material.normal() ? material.normal() : m_flatNormal.get();
        Texture* metallic = material.metallicMap() ? material.metallicMap() : scalarTexture(material.metallic());
        Texture* roughness = material.roughnessMap() ? material.roughnessMap() : scalarTexture(material.roughness());
        Texture* faceMask = material.faceMaskMap() ? material.faceMaskMap() : m_white.get();
        const VkDescriptorSet textures = m_descriptors.materialSet(albedo, normal, metallic, roughness, faceMask);
        if (!textures)
        {
            continue;
        }
        VulkanVirtualGeometry::Push push{};
        push.color[0] = material.albedoColor().x;
        push.color[1] = material.albedoColor().y;
        push.color[2] = material.albedoColor().z;
        // The alpha under which a pixel is cut out, for the rasterizer's clusters; under 0
        // for a material that cuts nothing out (virtual_surface_body.glsl).
        push.color[3] = material.cutout() ? std::max(material.alphaCutoff(), 0.f) : -1.f;
        push.params[0] = mode;
        push.params[1] = readNormal && material.normal() ? 1.f : 0.f;
        push.params[2] = static_cast<float>(entry.id);
        push.params[3] = 1.f;
        push.size[0] = static_cast<float>(m_virtualDraw.width);
        push.size[1] = static_cast<float>(m_virtualDraw.height);
        push.size[2] = 1.f;
        push.size[3] = static_cast<float>(m_virtualDraw.hardwareFirst);
        vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_virtual.layout(), 1, 1, &textures, 0, nullptr);
        vkCmdPushConstants(commandBuffer, m_virtual.layout(), VulkanVirtualGeometry::kPushStages, 0, sizeof(push), &push);
        m_virtual.drawHardware(commandBuffer, buffers[4], m_virtualDraw.hardwareArgs, entry.doubleSided);
        m_virtual.drawResolve(commandBuffer);
        recordIndexedDraw(m_frameStats.drawsOpaque, 3);
        recordIndexedDraw(m_frameStats.drawsOpaque, 3);
    }
    m_virtualMaterials.clear();
}

void VulkanRenderSystem::drawInstanced(VkCommandBuffer commandBuffer)
{
    // The runs that cast are kept for the shadow pass, which comes after this one.
    m_instancedCasters.clear();
    if (m_meshes)
    {
        for (const InstancedDraw& draw : m_instancedDraws)
        {
            if (!draw.run.castShadows)
            {
                continue;
            }
            InstancedCaster caster;
            caster.gpu = m_meshes->get(*draw.mesh);
            caster.instances = m_compute.buffer(draw.run.instances);
            caster.indirect = draw.run.indirect != 0 ? m_compute.buffer(draw.run.indirect) : VK_NULL_HANDLE;
            caster.run = draw.run;
            caster.skinOffset = draw.skinOffset;
            if (caster.gpu && caster.gpu->valid() && caster.instances)
            {
                m_instancedCasters.push_back(caster);
            }
        }
    }
    if (m_instancedDraws.empty() || !m_meshes)
    {
        m_instancedDraws.clear();
        return;
    }
    for (const InstancedDraw& draw : m_instancedDraws)
    {
        const VulkanGpuMesh* gpu = m_meshes->get(*draw.mesh);
        const VkBuffer instances = m_compute.buffer(draw.run.instances);
        if (!gpu || !gpu->valid() || !instances)
        {
            continue;
        }
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, draw.pipeline);
        vkCmdPushConstants(
            commandBuffer,
            m_pipelines.geometryLayout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GeometryPushConstants),
            &draw.push);
        const VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(commandBuffer, 2, 1, &instances, &zero);
        const VkDescriptorSet sets[] = {
            m_descriptors.frameSet(m_frameIndex), draw.textures, m_descriptors.skinSet(m_frameIndex)};
        vkCmdBindDescriptorSets(
            commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.geometryLayout(), 0, 3, sets, 1, &draw.skinOffset);
        const VkBuffer vertexBuffers[] = {gpu->vertexBuffer(), gpu->skinBuffer()};
        const VkDeviceSize vertexOffsets[] = {0, 0};
        vkCmdBindVertexBuffers(commandBuffer, 0, 2, vertexBuffers, vertexOffsets);
        vkCmdBindIndexBuffer(commandBuffer, gpu->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
        if (draw.run.indirect != 0)
        {
            vkCmdDrawIndexedIndirect(
                commandBuffer, m_compute.buffer(draw.run.indirect), draw.run.indirectOffset, 1, sizeof(std::uint32_t) * 5);
        }
        else
        {
            // The instance index is the record's.
            vkCmdDrawIndexed(
                commandBuffer, draw.run.indexCount, draw.run.count, draw.run.indexOffset, 0, draw.run.firstRecord);
        }
        // With a count from the GPU this is the most it can be.
        recordIndexedDraw(m_frameStats.drawsOpaque, draw.run.indexCount * draw.run.count);
    }
    m_instancedDraws.clear();
}

void VulkanRenderSystem::beginMeshBatch()
{
    m_meshBatchOpen = m_frameOpen;
}

void VulkanRenderSystem::endMeshBatch()
{
    flushMeshBatch();
    m_meshBatchOpen = false;
}

void VulkanRenderSystem::flushMeshBatch()
{
    if (m_pendingMeshes.empty() || m_meshCommit)
    {
        return;
    }
    if (!m_frameOpen)
    {
        m_pendingMeshes.clear();
        return;
    }
    m_meshCommit = true;
    const MeshDrawView view = meshDrawView();
    const std::uint32_t count = static_cast<std::uint32_t>(m_pendingMeshes.size());
    if (m_pendingPlans.size() < count)
    {
        m_pendingPlans.resize(count);
    }
    // The plan of a mesh reads the mesh, the material and the camera and writes nothing but
    // itself: every mesh of the run on the pool.
    parallelFor(
        count,
        count >= kMeshPlanSpread || spreadAll() ? kMeshPlanGrain : count,
        [&](std::uint32_t begin, std::uint32_t end, unsigned) {
            for (std::uint32_t i = begin; i < end; ++i)
            {
                m_pendingPlans[i] = planMeshDraw(m_pendingMeshes[i].input, view);
            }
        });
    // The rest touches the renderer's lists and caches: here, in the order of the calls.
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const PendingMesh& pending = m_pendingMeshes[i];
        commitMesh(pending.input, m_pendingPlans[i], view.viewProj, pending.skinPalette, pending.skinCount, true);
    }
    m_pendingMeshes.clear();
    m_meshCommit = false;
    // The palettes of the run are only promised to last this long.
    runSkinJobs();
}

void VulkanRenderSystem::commitMesh(
    const MeshDrawInput& input,
    const MeshDrawPlan& plan,
    const Matrix4& viewProj,
    const Matrix4* skinPalette,
    std::uint32_t skinCount,
    bool lastingPalette)
{
    const Mesh& mesh = *input.mesh;
    const Material& material = *input.material;
    const Matrix4& world = input.world;
    const void* motionObject = input.motionObject;
    const std::uint32_t motionSlot = input.motionSlot;
    const float dissolve = input.dissolve;
    const float dissolveStyle = input.dissolveStyle;

    switch (plan.route)
    {
    case MeshRoute::Skip:
        return;
    case MeshRoute::Decal:
    {
        if (!plan.visible)
        {
            recordFrustumCull();
            return;
        }
        DecalDraw queued;
        queued.world = world;
        queued.local = plan.decalLocal;
        queued.albedo = material.albedo();
        queued.normal = material.normal();
        queued.color = material.albedoColor();
        m_decalDraws.push_back(queued);
        return;
    }
    case MeshRoute::Overlay:
        if (!plan.visible)
        {
            recordFrustumCull();
            return;
        }
        m_overlayMotionObject = motionObject;
        m_overlayMotionSlot = motionSlot;
        runMeshOverlayPasses(*this, plan, input, m_white.get(), skinPalette, skinCount);
        m_overlayMotionObject = nullptr;
        return;
    case MeshRoute::Surface:
        break;
    }

    Texture* albedo = material.albedo() ? material.albedo() : m_white.get();
    Texture* normal = material.normal() ? material.normal() : m_flatNormal.get();
    Texture* metallic =
        material.metallicMap() ? material.metallicMap() : scalarTexture(material.metallic());
    Texture* roughness =
        material.roughnessMap() ? material.roughnessMap() : scalarTexture(material.roughness());
    // The face mask of the Toon shaders (FaceShade.h): white when there is none.
    Texture* faceMask = material.faceMaskMap() ? material.faceMaskMap() : m_white.get();
    const VkDescriptorSet textures = m_descriptors.materialSet(albedo, normal, metallic, roughness, faceMask);
    if (!textures)
    {
        return;
    }
    const VkPipeline pipeline = m_pipelines.geometry(plan.shaderName, material.doubleSided());
    if (!pipeline || !m_meshes)
    {
        return;
    }
    const VulkanGpuMesh* gpu = m_meshes->get(mesh);
    if (!gpu || !gpu->valid())
    {
        return;
    }

    Frame& frame = m_frames[m_frameIndex];
    if (!m_frameUboWritten)
    {
        // The block as it is at the first draw. endFrame writes the final one.
        m_frameUboWritten = true;
        frame.ubo->write(&m_frameUbo, sizeof(FrameUBO));
    }

    GeometryPushConstants push{};
    push.mvp = viewProj * world;
    push.model = world;
    push.color[0] = material.albedoColor().x;
    push.color[1] = material.albedoColor().y;
    push.color[2] = material.albedoColor().z;
    push.color[3] = material.alphaCutoff();
    push.dissolve = plan.solidAmount;
    push.dissolveStyle = plan.solidStyle;
    dissolveSweepBounds(mesh.bounds(), push.sweepMinY, push.sweepHeight);
    if (plan.terrainShader || material.terrainLayersActive())
    {
        push.terrain0[0] = material.terrainMaxHeight();
        push.terrain0[1] = material.terrainWorldTiling();
        push.terrain0[2] = material.terrainHeightDirtStart();
        push.terrain0[3] = material.terrainHeightRockStart();
        push.terrain1[0] = material.terrainHeightSnowStart();
        push.terrain1[1] = material.terrainSlopeStart();
        push.terrain1[2] = material.terrainSlopeFull();
        push.terrain1[3] = material.terrainTriplanarStrength();
        push.styleMetallic = material.metallic();
        push.styleRoughness = material.roughness();
    }
    else
    {
        // A Toon shader reads terrain0 and terrain1 as the face shade (FaceShade.h), all
        // zero when the material has none: the terrain's defaults would turn it on.
        std::memcpy(push.terrain0, plan.faceShade.v[0], sizeof(push.terrain0));
        std::memcpy(push.terrain1, plan.faceShade.v[1], sizeof(push.terrain1));
    }
    if (visualStyleIsPainted(visualStyle()))
    {
        // That style keeps the object's key where the others keep a material scalar: each
        // object wavers by itself (watercolor.glsl).
        push.styleMetallic =
            paintedSurfaceCode(visualStyle(), watercolorObjectKey(motionObject, world), watercolor(), pencil());
    }

    // The pose key of the shadow tiles this mesh reaches comes with the upload (runSkinJobs).
    std::uint32_t skinJob = kNoSkinJob;
    const std::uint32_t skinOffset = queueSkin(skinPalette, skinCount, skinJob, lastingPalette);
    bool hidden = false;
    if (!plan.visible)
    {
        if (!plan.shadowOnly)
        {
            recordFrustumCull();
        }
    }
    else
    {
        hidden = plan.cameraInside ? false : occlusionHides(plan.occlusionKey, plan.worldBounds);
        if (plan.requestOcclusion)
        {
            OcclusionRequest request;
            request.key = plan.occlusionKey;
            request.bounds = plan.worldBounds;
            m_occlusionRequests.push_back(request);
        }
        if (hidden)
        {
            recordOcclusionCull();
        }
        if (!hidden && !plan.solidGone)
        {
            if (plan.skinShader)
            {
                m_skinQueued = true;
            }
            // The pose, for the motion pass: its previous position is the bind vertex under
            // the palette this instance had in the history's frame.
            std::uint32_t poseFirst = 0;
            std::uint32_t poseCount = 0;
            if (motionObject && skinPalette && skinCount > 0 && skinOffset != 0 && !plan.terrainShader)
            {
                // queueSkin already copied it.
                poseCount = m_skinJobs[skinJob].count;
                poseFirst = m_skinJobs[skinJob].poseFirst;
            }
            for (int span = 0; span < plan.spanCount; ++span)
            {
                const MeshLodDraw& lod = plan.spans[span];
                if (lod.indexCount == 0)
                {
                    continue;
                }
                OpaqueDraw queued;
                queued.poseFirst = poseFirst;
                queued.poseCount = poseCount;
                queued.mesh = &mesh;
                queued.shaderName = plan.shaderName;
                queued.terrain = plan.terrainShader;
                queued.push = push;
                queued.push.lodFade = lod.fade;
                queued.push.lodInvert = lod.invert;
                queued.textures = textures;
                queued.indexOffset = lod.indexOffset;
                queued.indexCount = lod.indexCount;
                queued.skinOffset = skinOffset;
                queued.motionObject = motionObject;
                queued.motionSlot = motionSlot;
                queued.bucket = plan.bucket;
                queued.doubleSided = material.doubleSided();
                m_opaqueDraws.push_back(queued);
            }
        }
    }

    // Shadows are cast from outside the camera too: queued whether or not the mesh is visible.
    // A face casts pushed back along the light (FaceShade.h): it does not shade itself.
    const std::uint32_t shadowFirst = static_cast<std::uint32_t>(m_shadowDraws.size());
    // A mesh told not to cast (setMeshShadowCasting) queues none.
    const int shadowSpans = m_noShadowNext ? 0 : plan.spanCount;
    for (int span = 0; span < shadowSpans; ++span)
    {
        const MeshLodDraw& lod = plan.spans[span];
        if (lod.indexCount == 0)
        {
            continue;
        }
        ShadowDraw draw;
        draw.mesh = &mesh;
        draw.world = world;
        draw.indexOffset = lod.indexOffset;
        draw.indexCount = lod.indexCount;
        draw.skinOffset = skinOffset;
        // runSkinJobs writes it for a skinned draw.
        draw.poseKey = 0;
        draw.lodFade = lod.fade;
        draw.lodInvert = lod.invert;
        draw.dissolve = dissolve;
        draw.dissolveStyle = dissolveStyle;
        draw.bounds = plan.worldBounds;
        draw.cutout = plan.alphaTested;
        draw.alphaCutoff = material.alphaCutoff();
        draw.albedo = albedo;
        draw.facePush = plan.faceShadow != FaceShadowCast::Full || input.shadowPush > 0.f;
        draw.push = input.shadowPush;
        if (plan.faceShadow == FaceShadowCast::Masked)
        {
            // The parts that are not the face, then the face (drawShadowPass).
            draw.faceShade = plan.faceShade.v[0][3];
            draw.faceMask = material.faceMaskMap();
            m_shadowDraws.push_back(draw);
            draw.faceShade = -draw.faceShade;
        }
        m_shadowDraws.push_back(draw);
    }
    if (skinJob != kNoSkinJob)
    {
        m_skinJobs[skinJob].shadowFirst = shadowFirst;
        m_skinJobs[skinJob].shadowCount = static_cast<std::uint32_t>(m_shadowDraws.size()) - shadowFirst;
    }

    if (!plan.visible || hidden)
    {
        return;
    }
    m_overlayMotionObject = motionObject;
    m_overlayMotionSlot = motionSlot;
    runMeshOverlayPasses(*this, plan, input, m_white.get(), skinPalette, skinCount);
    m_overlayMotionObject = nullptr;
    if (plan.outline)
    {
        for (int span = 0; span < plan.spanCount; ++span)
        {
            const MeshLodDraw& lod = plan.spans[span];
            if (lod.indexCount == 0)
            {
                continue;
            }
            OutlineDraw queued;
            queued.mesh = &mesh;
            queued.indexOffset = lod.indexOffset;
            queued.indexCount = lod.indexCount;
            queued.skinOffset = skinOffset;
            queued.mvp = push.mvp;
            queued.model = world;
            queued.lodFade = lod.fade;
            queued.lodInvert = lod.invert;
            queued.dissolve = plan.solidAmount;
            queued.dissolveStyle = plan.solidStyle;
            queued.color[0] = plan.outlineColor.x;
            queued.color[1] = plan.outlineColor.y;
            queued.color[2] = plan.outlineColor.z;
            queued.color[3] = 1.f;
            m_outlineDraws.push_back(queued);
        }
    }
}

void VulkanRenderSystem::drawTransparent(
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
    if (!m_frameOpen || indexCount == 0)
    {
        m_transparentPending = false;
        return;
    }
    // Out of the camera's view: not queued, like an opaque mesh. A posed mesh is kept: its
    // box is the bind pose's.
    if (m_hasFrustum && !(skinPalette && skinCount > 0))
    {
        const Aabb& local = mesh.bounds();
        if (!local.empty && !frustumContains(m_frustum, transformAabb(world, local)))
        {
            m_transparentPending = false;
            recordFrustumCull();
            return;
        }
    }
    TransparentDraw draw;
    draw.mesh = &mesh;
    draw.texture = texture;
    draw.world = world;
    draw.indexOffset = indexOffset;
    draw.indexCount = indexCount;
    draw.blend = blend;
    draw.halfRes = halfRes;
    draw.shader = shader ? shader : "";
    draw.skinOffset = uploadSkin(skinPalette, skinCount);
    draw.dissolve = dissolve;
    draw.dissolveStyle = dissolveStyle;
    if (color)
    {
        draw.color[0] = color[0];
        draw.color[1] = color[1];
        draw.color[2] = color[2];
        draw.color[3] = color[3];
    }
    if (m_overlayMotionObject && draw.shader == "outline_hull")
    {
        draw.motionObject = m_overlayMotionObject;
        draw.motionSlot = m_overlayMotionSlot;
    }
    m_transparentDraws.push_back(draw);
    m_transparentPending = true;
}

void VulkanRenderSystem::tagTransparentOrder(int order, float tie)
{
    if (!m_transparentPending || m_transparentDraws.empty())
    {
        return;
    }
    m_transparentPending = false;
    TransparentDraw& draw = m_transparentDraws.back();
    draw.manualOrder = true;
    draw.sortOrder = order;
    draw.sortTie = tie;
}

void VulkanRenderSystem::tagTransparentSorted()
{
    if (!m_transparentPending || m_transparentDraws.empty())
    {
        return;
    }
    m_transparentDraws.back().sorted = true;
}

void VulkanRenderSystem::tagSpriteFx(const SpriteFxBlock& fx)
{
    if (!m_transparentPending || m_transparentDraws.empty())
    {
        return;
    }
    m_transparentDraws.back().fx = fx;
}

void VulkanRenderSystem::tagSecondTexture(Texture* texture, const SpriteFxBlock& how)
{
    if (!m_transparentPending || m_transparentDraws.empty() || !texture)
    {
        return;
    }
    m_transparentDraws.back().second = texture;
    m_transparentDraws.back().fx = how;
}

void VulkanRenderSystem::tagUiFx(const SpriteFxBlock& fx)
{
    if (!m_uiFxPending || m_uiDraws.empty())
    {
        return;
    }
    m_uiDraws.back().fx = fx;
    m_uiFxPending = false;
}

void VulkanRenderSystem::drawForward(
    const Mesh& mesh,
    Texture* texture,
    const Matrix4& world,
    std::uint32_t indexOffset,
    std::uint32_t indexCount,
    const float* color,
    const char* shader,
    const Matrix4* skinPalette,
    std::uint32_t skinCount)
{
    // drawTransparent may leave it out (out of view): then the last draw is another's.
    const std::size_t before = m_transparentDraws.size();
    drawTransparent(
        mesh, texture, world, indexOffset, indexCount, TransparentBlend::Alpha, color, shader, skinPalette, skinCount);
    if (m_transparentDraws.size() > before)
    {
        m_transparentDraws.back().opaque = true;
        m_transparentDraws.back().halfRes = false;
    }
}

bool VulkanRenderSystem::isLowFrequency(const Matrix4& world, const Aabb& local) const
{
    const Aabb box = transformAabb(world, local);
    const float pixels = projectedMaxPixels(
        m_projection * m_view,
        box,
        static_cast<float>(m_renderExtent.width),
        static_cast<float>(m_renderExtent.height));
    return isLowFrequencyPixels(pixels);
}

void VulkanRenderSystem::drawUi(
    const Mesh& mesh,
    Texture* texture,
    const Matrix4& canvasProj,
    const UiScissor* scissor)
{
    m_uiFxPending = false;
    if (!m_frameOpen || mesh.indexCount() == 0)
    {
        return;
    }
    UiDraw draw;
    draw.mesh = &mesh;
    draw.texture = texture;
    draw.canvasProj = canvasProj;
    if (scissor && scissor->width > 0 && scissor->height > 0)
    {
        draw.scissor = true;
        draw.scissorX = scissor->x;
        draw.scissorY = scissor->y;
        draw.scissorW = scissor->width;
        draw.scissorH = scissor->height;
    }
    m_uiDraws.push_back(draw);
    m_uiFxPending = true;
}

void VulkanRenderSystem::setRenderViewport(VkCommandBuffer commandBuffer)
{
    // Same shape as setSwapchainViewport: y up, through a negative height.
    VkViewport viewport{};
    viewport.x = 0.f;
    viewport.y = static_cast<float>(m_renderExtent.height);
    viewport.width = static_cast<float>(m_renderExtent.width);
    viewport.height = -static_cast<float>(m_renderExtent.height);
    viewport.minDepth = 0.f;
    viewport.maxDepth = 1.f;
    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
    VkRect2D scissor{};
    scissor.extent = m_renderExtent;
    vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
}

void VulkanRenderSystem::setSwapchainViewport(VkCommandBuffer commandBuffer)
{
    VkViewport viewport{};
    viewport.x = 0.f;
    viewport.y = static_cast<float>(m_swapchain.extent().height);
    viewport.width = static_cast<float>(m_swapchain.extent().width);
    viewport.height = -static_cast<float>(m_swapchain.extent().height);
    viewport.minDepth = 0.f;
    viewport.maxDepth = 1.f;
    VkRect2D scissor{};
    scissor.extent = m_swapchain.extent();
    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
    vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
}

void VulkanRenderSystem::drawShadowPass()
{
    if (!m_targets.shadowImage() || !m_pipelines.shadow())
    {
        return;
    }

    const VkBuffer instances = instanceBuffer();
    const VkDeviceSize instanceOffset = 0;
    if (!instances)
    {
        return;
    }
    // Group the casters that share everything but the world matrix. Cutout casters also
    // share the albedo they clip against, masked faces their mask and which part they
    // draw, and faces their push back along the light.
    const auto shadowKey = [](const ShadowDraw& draw) {
        return std::make_tuple(
            draw.cutout,
            draw.cutout ? draw.albedo : nullptr,
            draw.cutout ? draw.alphaCutoff : 0.f,
            draw.faceShade,
            draw.faceShade != 0.f ? draw.faceMask : nullptr,
            draw.facePush,
            draw.mesh,
            draw.indexOffset,
            draw.indexCount,
            draw.skinOffset,
            draw.lodFade,
            draw.lodInvert,
            draw.dissolve,
            draw.dissolveStyle);
    };
    const auto sameShadowBatch = [&](const ShadowDraw& a, const ShadowDraw& b) {
        return shadowKey(a) == shadowKey(b);
    };
    parallelStableSort(m_shadowDraws, m_shadowSortScratch, [&](const ShadowDraw& a, const ShadowDraw& b) {
        return shadowKey(a) < shadowKey(b);
    });
    Frame& frame = m_frames[m_frameIndex];
    ++m_shadowFrame;
    const bool preserveShadows = m_shadowHistoryValid;
    const int lightCount = static_cast<int>(m_frameUbo.lightCount[0]);

    std::memset(m_frameUbo.shadowMatrix, 0, sizeof(m_frameUbo.shadowMatrix));
    std::memset(m_frameUbo.shadowTile, 0, sizeof(m_frameUbo.shadowTile));
    m_frameUbo.shadowParams[0] = shadowFilterPhase(taaActive(), m_taaFrame);
    for (int i = 0; i < kShadowLayers; ++i)
    {
        const Matrix4 id = Matrix4::identity();
        std::memcpy(m_frameUbo.shadowMatrix[i], id.m, sizeof(id.m));
    }
    // Every map of the frame gets its tile of the atlas. A map that keeps the tile it had
    // may also keep what is drawn in it, unless the image itself was lost.
    m_shadowAtlas.assign(m_lights, m_shadowSlot, lightCount);
    if (!preserveShadows)
    {
        m_shadowAtlas.invalidate();
    }
    // After the sort above: a key belongs to the draw at the same index.
    const std::uint32_t casters = m_meshes ? static_cast<std::uint32_t>(m_shadowDraws.size()) : 0u;
    m_shadowCasterKeys.resize(m_shadowDraws.size());
    parallelFor(
        static_cast<std::uint32_t>(m_shadowDraws.size()),
        spreadAll() ? 1u
                    : m_shadowDraws.size() >= kShadowKeySpread ? kShadowKeyGrain
                                                               : static_cast<std::uint32_t>(m_shadowDraws.size()),
        [&](std::uint32_t begin, std::uint32_t end, unsigned) {
            for (std::uint32_t i = begin; i < end; ++i)
            {
                m_shadowCasterKeys[i] = shadowHashCaster(kShadowHashSeed, m_shadowDraws[i]);
            }
        });

    // The runs of casters that differ only in their world matrix: m_shadowDraws is sorted,
    // so each is a range. What a map needs of a run that is not thread safe to look up (the
    // mesh on the GPU, the set of a clipped caster) is looked up here, once for every map.
    m_shadowRuns.clear();
    const bool clipPipeline = m_pipelines.shadowCutout() != VK_NULL_HANDLE;
    for (std::uint32_t first = 0; first < casters;)
    {
        std::uint32_t end = first + 1;
        while (end < casters && sameShadowBatch(m_shadowDraws[first], m_shadowDraws[end]))
        {
            ++end;
        }
        const ShadowDraw& lead = m_shadowDraws[first];
        ShadowRun run;
        run.first = first;
        run.end = end;
        run.gpu = lead.mesh ? m_meshes->get(*lead.mesh) : nullptr;
        // The clipped shader: an alpha cutout, a masked face (FaceShade.h), or both.
        if ((lead.cutout || lead.faceShade != 0.f) && clipPipeline)
        {
            Texture* albedo = lead.albedo ? lead.albedo : m_white.get();
            Texture* faceMask = lead.faceMask ? lead.faceMask : m_white.get();
            run.clipSet =
                m_descriptors.materialSet(albedo, m_flatNormal.get(), m_white.get(), m_white.get(), faceMask);
        }
        m_shadowRuns.push_back(run);
        first = end;
    }


    VkImageMemoryBarrier toDepth{};
    toDepth.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toDepth.oldLayout = preserveShadows ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    toDepth.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    toDepth.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDepth.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDepth.image = m_targets.shadowImage();
    toDepth.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    toDepth.subresourceRange.levelCount = 1;
    toDepth.subresourceRange.layerCount = 1;
    toDepth.srcAccessMask = preserveShadows ? VK_ACCESS_SHADER_READ_BIT : 0;
    toDepth.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(
        frame.commandBuffer,
        preserveShadows ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &toDepth);

    // The granular liquids that cast (liquid_shadow.glsl): their grids, each known to the
    // maps by its place here.
    const LiquidSurfaceDraw* heaps[VulkanLiquidSurface::kMaxDraws]{};
    VkBuffer heapCells[VulkanLiquidSurface::kMaxDraws]{};
    std::uint32_t heapCount = 0;
    for (const LiquidSurfaceDraw& liquid : m_liquidDraws)
    {
        const VkBuffer cells = liquidCastsShadow(liquid) ? m_compute.buffer(liquid.cells) : VK_NULL_HANDLE;
        if (cells && heapCount < VulkanLiquidSurface::kMaxDraws)
        {
            heaps[heapCount] = &liquid;
            heapCells[heapCount++] = cells;
        }
    }
    if (heapCount > 0)
    {
        m_liquid.prepareShadows(m_frameIndex, heapCells, heapCount);
    }
    std::uint32_t heapCasts = 0;

    // The maps of the frame, in the order they are drawn.
    std::uint32_t mapCount = 0;
    for (int lightIndex = 0; lightIndex < lightCount && lightIndex < kMaxShadowLights; ++lightIndex)
    {
        const LightData& light = m_lights[lightIndex];
        if (!light.castShadows || light.shadowStrength <= 0.f)
        {
            continue;
        }
        const int slot = lightIndex < kMaxLights ? m_shadowSlot[lightIndex] : -1;
        if (slot < 0)
        {
            continue;
        }
        // The point shader writes gl_FragDepth. The sun uses the other pipeline,
        // which does not, so its depth stays the biased raster depth.
        const bool point = light.type == LightType::Point;
        const VkPipeline pipeline = point ? m_pipelines.shadowPoint() : m_pipelines.shadow();
        if (!pipeline)
        {
            continue;
        }
        const int faces = shadowFaceCount(light.type);
        for (int face = 0; face < faces; ++face)
        {
            // The sky occluder is read through its 256 m cascade only.
            if (light.skyOccluder && face != kDirectionalCascades - 1)
            {
                continue;
            }
            const int layer = shadowLayer(slot, face);
            const ShadowTile& tile = m_shadowAtlas.tile(slot, face);
            if (layer >= kShadowAtlasMaps || !tile.valid() || !m_targets.shadowFramebuffer())
            {
                // The atlas had no room for this map: the shaders leave the light unshadowed.
                continue;
            }
            const vector3 focus = shadowFocus(light, face, m_cameraPos, m_view);
            const Matrix4 glViewProj =
                shadowViewProjection(light, face, focus, tile.size, kShadowAtlasCubeFovDegrees);
            if (m_shadowMaps.size() <= mapCount)
            {
                m_shadowMaps.resize(mapCount + 1);
            }
            ShadowMapJob& map = m_shadowMaps[mapCount++];
            map.lightIndex = lightIndex;
            map.slot = slot;
            map.face = face;
            map.point = point;
            map.pipeline = pipeline;
            map.tile = tile;
            map.view = shadowView(light, face, focus, tile.size);
            map.frustum = extractFrustum(glViewProj);
            map.viewProj = glClipToVulkan(glViewProj);
            map.draw = false;
            map.commands = VK_NULL_HANDLE;
            map.drawn.clear();
            std::memcpy(m_frameUbo.shadowMatrix[layer], map.viewProj.m, sizeof(map.viewProj.m));
            shadowTileRect(tile, m_shadowAtlas.layout(), m_frameUbo.shadowTile[layer]);

            // What this map is drawn from: its matrix, and every caster that reaches it.
            map.viewKey = shadowHash(kShadowHashSeed, glViewProj.m, sizeof(glViewProj.m));
            if (point)
            {
                const float farPlane = shadowFarPlane(light);
                map.viewKey = shadowHash(map.viewKey, &farPlane, sizeof(farPlane));
            }
            // The heaps this map holds, each with its block.
            map.heaps.clear();
            for (std::uint32_t i = 0; i < heapCount && !point; ++i)
            {
                LiquidShadowBlock block;
                ShadowHeap heap;
                heap.liquid = i;
                // Vulkan's clip has y down, and so has its picture.
                if (heapCasts < VulkanLiquidSurface::kMaxShadowCasts &&
                    fillLiquidShadowBlock(
                        *heaps[i], glViewProj, light.type == LightType::Directional, tile.x, tile.y, tile.size, 1.f, block, heap.rect))
                {
                    heap.blockOffset = m_liquid.writeShadowBlock(m_frameIndex, heapCasts++, block);
                    map.heaps.push_back(heap);
                }
            }
        }
    }

    // The casters each map holds, every map on its own. A handful of maps over a few casters
    // is done sooner here than the pool wakes.
    const std::uint64_t cullWork = static_cast<std::uint64_t>(mapCount) * casters;
    parallelFor(mapCount, cullWork >= kShadowSpreadWork || spreadAll() ? 1u : mapCount, [&](std::uint32_t begin, std::uint32_t end, unsigned) {
        for (std::uint32_t i = begin; i < end; ++i)
        {
            ShadowMapJob& map = m_shadowMaps[i];
            map.contentKey = shadowContentKey(map.viewKey, map.frustum, m_shadowDraws, m_shadowCasterKeys);
        }
    });

    // The instanced runs that cast (kept by drawInstanced): where each copy is only the
    // GPU knows, so they are taken to reach every map and to have moved since the last frame.
    // A run that says it stands still (InstancedMeshDraw::stillKey) goes by that instead.
    for (const InstancedCaster& caster : m_instancedCasters)
    {
        const std::uint64_t moved = caster.run.stillKey != 0 ? caster.run.stillKey : m_shadowFrame;
        for (std::uint32_t i = 0; i < mapCount; ++i)
        {
            m_shadowMaps[i].contentKey = shadowHash(m_shadowMaps[i].contentKey, &moved, sizeof(moved));
        }
    }
    // A heap is never taken to stand still: a map one reaches is drawn again.
    for (std::uint32_t i = 0; i < mapCount; ++i)
    {
        if (!m_shadowMaps[i].heaps.empty())
        {
            m_shadowMaps[i].contentKey = shadowHash(m_shadowMaps[i].contentKey, &m_shadowFrame, sizeof(m_shadowFrame));
        }
    }

    // Which maps are drawn again. A tile that already holds exactly that is left as it is.
    std::uint32_t toDraw = 0;
    for (std::uint32_t i = 0; i < mapCount; ++i)
    {
        ShadowMapJob& map = m_shadowMaps[i];
        const LightData& light = m_lights[map.lightIndex];
        if (m_shadowAtlas.holds(map.slot, map.face, map.contentKey))
        {
            continue;
        }
        // The 256 m cascade lets casters that moved wait: it is drawn again when its
        // texel snap moves, and otherwise every fourth frame.
        if (light.type == LightType::Directional && map.face == kDirectionalCascades - 1 &&
            !redrawFarCascade(true, m_shadowAtlas.holdsView(map.slot, map.face, map.viewKey), m_shadowFrame))
        {
            continue;
        }
        m_shadowAtlas.drawn(map.slot, map.face, map.contentKey, map.viewKey);
        map.draw = true;
        ++toDraw;
    }

    // Records one map. Runs on any worker, into that worker's own command buffer, or on the
    // frame thread into the frame's. Reads the frame's lists; writes only its map.
    const auto recordMap = [&](VkCommandBuffer commands, ShadowMapJob& map, std::vector<std::uint32_t>& visibleScratch) {
        const LightData& light = m_lights[map.lightIndex];
        const bool point = map.point;
        VkViewport viewport{};
        viewport.x = static_cast<float>(map.tile.x);
        viewport.y = static_cast<float>(map.tile.y);
        viewport.width = static_cast<float>(map.tile.size);
        viewport.height = static_cast<float>(map.tile.size);
        viewport.minDepth = 0.f;
        viewport.maxDepth = 1.f;
        VkRect2D scissor{};
        scissor.offset = {map.tile.x, map.tile.y};
        scissor.extent = {static_cast<uint32_t>(map.tile.size), static_cast<uint32_t>(map.tile.size)};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        vkCmdBindVertexBuffers(commands, 2, 1, &instances, &instanceOffset);

        VkPipeline bound = VK_NULL_HANDLE;
        VkDescriptorSet boundCutout = VK_NULL_HANDLE;
        std::uint32_t boundSkin = ~0u;
        VkBuffer boundVertex = VK_NULL_HANDLE;
        VkBuffer boundSkinBuffer = VK_NULL_HANDLE;
        VkBuffer boundIndex = VK_NULL_HANDLE;
        // mvp and model are the full matrices of a single draw. For an instanced draw they
        // are the light view-projection and view: instance.inc.glsl appends each world.
        const auto emit = [&](const ShadowRun& run,
                              const ShadowDraw& draw,
                              const Matrix4& mvp,
                              const Matrix4& model,
                              std::uint32_t instanceCount,
                              std::uint32_t firstInstance) {
            const VulkanGpuMesh* gpu = run.gpu;
            if (!gpu || !gpu->valid())
            {
                return;
            }
            const bool clip = !point && run.clipSet != VK_NULL_HANDLE;
            const VkPipeline use = clip ? m_pipelines.shadowCutout() : map.pipeline;
            if (!use)
            {
                return;
            }
            if (use != bound)
            {
                vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, use);
                bound = use;
            }
            ShadowPushConstants push{};
            push.mvp = mvp;
            push.model = model;
            // Point lights store the radial limit. Cutout shadows store alphaCutoff.
            // The solid shadow shader does not read this component.
            if (light.type == LightType::Point)
            {
                push.model.m[15] = shadowFarPlane(light);
            }
            else if (clip && draw.cutout)
            {
                push.model.m[15] = draw.alphaCutoff;
            }
            else
            {
                // No alpha is below -1: a masked face that is not a cutout keeps every texel.
                push.model.m[15] = -1.f;
            }
            push.lodFade = draw.lodFade;
            push.lodInvert = draw.lodInvert;
            push.dissolve = draw.dissolve;
            push.dissolveStyle = draw.dissolveStyle;
            dissolveSweepBounds(draw.mesh->bounds(), push.sweepMinY, push.sweepHeight);
            push.faceShade = clip ? draw.faceShade : 0.f;
            vkCmdPushConstants(
                commands,
                m_pipelines.shadowLayout(),
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(ShadowPushConstants),
                &push);
            if (draw.skinOffset != boundSkin)
            {
                const VkDescriptorSet skinSet = m_descriptors.skinSet(m_frameIndex);
                const std::uint32_t skinOffset = draw.skinOffset;
                vkCmdBindDescriptorSets(
                    commands,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    m_pipelines.shadowLayout(),
                    0,
                    1,
                    &skinSet,
                    1,
                    &skinOffset);
                boundSkin = draw.skinOffset;
            }
            if (clip && run.clipSet != boundCutout)
            {
                vkCmdBindDescriptorSets(
                    commands,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    m_pipelines.shadowLayout(),
                    1,
                    1,
                    &run.clipSet,
                    0,
                    nullptr);
                boundCutout = run.clipSet;
            }
            const VkBuffer vertexBuffer = gpu->vertexBuffer();
            const VkBuffer skinBuffer = gpu->skinBuffer();
            if (vertexBuffer != boundVertex || skinBuffer != boundSkinBuffer)
            {
                const VkBuffer vertexBuffers[] = {vertexBuffer, skinBuffer};
                const VkDeviceSize vertexOffsets[] = {0, 0};
                vkCmdBindVertexBuffers(commands, 0, 2, vertexBuffers, vertexOffsets);
                boundVertex = vertexBuffer;
                boundSkinBuffer = skinBuffer;
            }
            const VkBuffer indexBuffer = gpu->indexBuffer();
            if (indexBuffer != boundIndex)
            {
                vkCmdBindIndexBuffer(commands, indexBuffer, 0, VK_INDEX_TYPE_UINT32);
                boundIndex = indexBuffer;
            }
            vkCmdDrawIndexed(commands, draw.indexCount, instanceCount, draw.indexOffset, 0, firstInstance);
            // One draw call. The triangle count covers every instance.
            map.drawn.push_back(draw.indexCount * instanceCount);
        };

        for (const ShadowRun& run : m_shadowRuns)
        {
            // The casters of the run this map keeps become one instanced draw.
            visibleScratch.clear();
            for (std::uint32_t i = run.first; i < run.end; ++i)
            {
                if (m_shadowDraws[i].mesh && frustumContains(map.frustum, m_shadowDraws[i].bounds))
                {
                    visibleScratch.push_back(i);
                }
            }
            // A masked face splits into its two draws through the clipped shader. A point
            // light has none: the first draw casts the whole range pushed, the second none.
            // A run shares faceShade and facePush (shadowKey), so its first draw decides.
            const ShadowDraw& lead = m_shadowDraws[run.first];
            const bool faceClip = lead.faceShade != 0.f && !point && m_pipelines.shadowCutout();
            const bool skipRun = lead.faceShade < 0.f && !faceClip;
            const bool pushed = lead.facePush && !(lead.faceShade > 0.f && faceClip);
            // A face by a few millimetres; a caster with a push of its own by that much,
            // whatever its size (casterShadowWorld).
            const auto casterWorld = [&](const ShadowDraw& draw) {
                if (!pushed)
                {
                    return draw.world;
                }
                const vector3 casterCenter = (draw.bounds.min + draw.bounds.max) * 0.5f;
                return draw.push > 0.f
                           ? casterShadowWorld(
                                 light, draw.world, casterCenter, (draw.bounds.max - draw.bounds.min).length() * 0.5f, draw.push)
                           : faceShadowWorld(light, draw.world, casterCenter, kFaceShadowPush);
            };
            if (skipRun)
            {
                continue;
            }
            const std::uint32_t visible = static_cast<std::uint32_t>(visibleScratch.size());
            InstanceRecord* worlds = nullptr;
            const std::uint32_t firstInstance = visible > 1 ? reserveInstances(visible, worlds) : 0u;
            if (worlds)
            {
                for (std::uint32_t i = 0; i < visible; ++i)
                {
                    // The shadow shaders multiply the light's matrix by this one. No pass
                    // draws over a shadow map, so nothing has to match bit for bit.
                    worlds[i].world = casterWorld(m_shadowDraws[visibleScratch[i]]);
                }
                emit(run, m_shadowDraws[visibleScratch[0]], map.viewProj, map.view, visible, firstInstance);
                continue;
            }
            for (const std::uint32_t index : visibleScratch)
            {
                const ShadowDraw& draw = m_shadowDraws[index];
                const Matrix4 world = casterWorld(draw);
                emit(run, draw, map.viewProj * world, map.view * world, 1, 0);
            }
        }

        // The instanced runs: the light's matrices, and each copy's world from its record
        // (instance.inc.glsl), in the run's one pose. Solid, whatever the material.
        for (const InstancedCaster& caster : m_instancedCasters)
        {
            if (map.pipeline != bound)
            {
                vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, map.pipeline);
                bound = map.pipeline;
            }
            ShadowPushConstants push{};
            push.mvp = map.viewProj;
            push.model = map.view;
            push.model.m[15] = point ? shadowFarPlane(light) : -1.f;
            vkCmdPushConstants(
                commands,
                m_pipelines.shadowLayout(),
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(ShadowPushConstants),
                &push);
            const VkDescriptorSet skinSet = m_descriptors.skinSet(m_frameIndex);
            vkCmdBindDescriptorSets(
                commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.shadowLayout(), 0, 1, &skinSet, 1, &caster.skinOffset);
            boundSkin = caster.skinOffset;
            const VkBuffer vertexBuffers[] = {caster.gpu->vertexBuffer(), caster.gpu->skinBuffer(), caster.instances};
            const VkDeviceSize vertexOffsets[] = {0, 0, 0};
            vkCmdBindVertexBuffers(commands, 0, 3, vertexBuffers, vertexOffsets);
            boundVertex = vertexBuffers[0];
            boundSkinBuffer = vertexBuffers[1];
            vkCmdBindIndexBuffer(commands, caster.gpu->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
            boundIndex = caster.gpu->indexBuffer();
            if (caster.indirect)
            {
                vkCmdDrawIndexedIndirect(commands, caster.indirect, caster.run.indirectOffset, 1, sizeof(std::uint32_t) * 5);
            }
            else
            {
                vkCmdDrawIndexed(
                    commands, caster.run.indexCount, caster.run.count, caster.run.indexOffset, 0, caster.run.firstRecord);
            }
            map.drawn.push_back(caster.run.indexCount);
        }

        // The heaps of sand, each through the pixels its box covers.
        for (const ShadowHeap& heap : map.heaps)
        {
            m_liquid.recordShadow(commands, m_frameIndex, heap.liquid, heap.blockOffset, heap.rect);
            map.drawn.push_back(3);
        }
    };

    // Each map is recorded by a worker into a secondary command buffer of its own; the
    // frame's buffer then runs them in order. One map, or no pool, records in place.
    const bool spread = toDraw > 1 &&
                        (static_cast<std::uint64_t>(toDraw) * casters >= kShadowSpreadWork || spreadAll()) &&
                        jobWorkerCount() > 1 && ensureWorkerCommands();
    if (spread)
    {
        VkCommandBufferInheritanceInfo inherit{};
        inherit.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
        inherit.renderPass = m_targets.shadowPass();
        inherit.subpass = 0;
        inherit.framebuffer = m_targets.shadowFramebuffer();
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags =
            VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT | VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        begin.pInheritanceInfo = &inherit;
        parallelFor(mapCount, 1, [&](std::uint32_t first, std::uint32_t last, unsigned worker) {
            for (std::uint32_t i = first; i < last; ++i)
            {
                ShadowMapJob& map = m_shadowMaps[i];
                if (!map.draw)
                {
                    continue;
                }
                const VkCommandBuffer commands = workerCommandBuffer(worker);
                if (!commands || vkBeginCommandBuffer(commands, &begin) != VK_SUCCESS)
                {
                    // Left for the frame thread below.
                    continue;
                }
                recordMap(commands, map, frame.workers[worker].visible);
                if (vkEndCommandBuffer(commands) == VK_SUCCESS)
                {
                    map.commands = commands;
                }
                else
                {
                    map.drawn.clear();
                }
            }
        });
    }

    for (std::uint32_t i = 0; i < mapCount; ++i)
    {
        ShadowMapJob& map = m_shadowMaps[i];
        if (!map.draw)
        {
            continue;
        }
        // The render area is the tile: the clear of the pass stays inside it.
        VkRect2D area{};
        area.offset = {map.tile.x, map.tile.y};
        area.extent = {static_cast<uint32_t>(map.tile.size), static_cast<uint32_t>(map.tile.size)};
        VkClearValue clear{};
        clear.depthStencil = {1.f, 0};
        VkRenderPassBeginInfo pass{};
        pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        pass.renderPass = m_targets.shadowPass();
        pass.framebuffer = m_targets.shadowFramebuffer();
        pass.renderArea = area;
        pass.clearValueCount = 1;
        pass.pClearValues = &clear;
        if (map.commands)
        {
            vkCmdBeginRenderPass(frame.commandBuffer, &pass, VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
            vkCmdExecuteCommands(frame.commandBuffer, 1, &map.commands);
        }
        else
        {
            vkCmdBeginRenderPass(frame.commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
            recordMap(frame.commandBuffer, map, m_shadowVisible);
        }
        vkCmdEndRenderPass(frame.commandBuffer);
        for (const std::uint32_t indices : map.drawn)
        {
            recordIndexedDraw(m_frameStats.drawsShadow, indices);
        }
    }

    VkImageMemoryBarrier toSample = toDepth;
    toSample.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    toSample.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toSample.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    toSample.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(
        frame.commandBuffer,
        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &toSample);

    {
        // Where the lighting and reflection passes find the sky occluder's shadow
        // (sky_visibility.glsl): its cube slot and the matrix its cascade was drawn with.
        const int occluder = skyOccluderIndex(m_lights, lightCount);
        const int occluderSlot = occluder >= 0 && occluder < kMaxShadowLights ? m_shadowSlot[occluder] : -1;
        const int occluderLayer = occluderSlot >= 0 ? shadowLayer(occluderSlot, kDirectionalCascades - 1) : -1;
        SkyBlock skyBlock;
        std::memcpy(skyBlock.v, m_frameUbo.sky, sizeof(skyBlock.v));
        // The index of its map, when the atlas gave it a tile.
        const bool occluderDrawn =
            occluderLayer >= 0 && occluderLayer < kShadowAtlasMaps && m_frameUbo.shadowTile[occluderLayer][2] > 0.f;
        setSkyOccluder(
            skyBlock,
            occluderDrawn ? occluderLayer : -1,
            occluderLayer >= 0 ? m_frameUbo.shadowMatrix[occluderLayer] : nullptr);
        std::memcpy(m_frameUbo.sky, skyBlock.v, sizeof(m_frameUbo.sky));
    }
    frame.ubo->write(&m_frameUbo, sizeof(FrameUBO));
    m_shadowHistoryValid = true;
}

bool VulkanRenderSystem::copySceneForDistortion()
{
    if (!m_frameOpen || !m_textureFactory)
    {
        return false;
    }
    auto* hdr = static_cast<VulkanGpuTexture*>(m_targets.hdr(m_frameIndex));
    if (!hdr || !hdr->image() || hdr->width() <= 0 || hdr->height() <= 0)
    {
        if (!m_sceneGrabLogged)
        {
            m_sceneGrabLogged = true;
            logError("Particle distortion: HDR target is not ready, scene copy skipped");
        }
        return false;
    }

    const int width = hdr->width();
    const int height = hdr->height();
    Texture* existing = m_sceneGrab[m_frameIndex].get();
    const bool sizeMatches =
        existing && existing->width() == width && existing->height() == height && existing->gpu();
    if (!sizeMatches)
    {
        if (existing)
        {
            forgetTexture(existing);
            m_sceneGrab[m_frameIndex].reset();
        }
        m_sceneGrabReadable[m_frameIndex] = false;

        std::unique_ptr<GpuTexture> gpu(
            m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Dynamic));
        if (!gpu ||
            !gpu->allocate(width, height, GpuTextureFormat::RGBA16F, nullptr, GpuSamplerMode::ClampLinear))
        {
            if (!m_sceneGrabLogged)
            {
                m_sceneGrabLogged = true;
                logError("Particle distortion: failed to allocate the scene copy");
            }
            return false;
        }
        m_sceneGrab[m_frameIndex] = std::make_unique<Texture>(std::move(gpu), PixelFormat::RGBA8Unorm);
    }

    auto* grab = static_cast<VulkanGpuTexture*>(m_sceneGrab[m_frameIndex]->gpu());
    if (!grab || !grab->image())
    {
        return false;
    }

    Frame& frame = m_frames[m_frameIndex];
    const bool readable = m_sceneGrabReadable[m_frameIndex];
    auto fillBarrier = [](VkImageMemoryBarrier& barrier,
                          VkImage image,
                          VkImageLayout oldLayout,
                          VkImageLayout newLayout,
                          VkAccessFlags srcAccess,
                          VkAccessFlags dstAccess) {
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = oldLayout;
        barrier.newLayout = newLayout;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;
        barrier.srcAccessMask = srcAccess;
        barrier.dstAccessMask = dstAccess;
    };

    VkImageMemoryBarrier toCopy[2]{};
    fillBarrier(
        toCopy[0],
        hdr->image(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
        VK_ACCESS_TRANSFER_READ_BIT);
    fillBarrier(
        toCopy[1],
        grab->image(),
        readable ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        readable ? VK_ACCESS_SHADER_READ_BIT : 0,
        VK_ACCESS_TRANSFER_WRITE_BIT);
    vkCmdPipelineBarrier(
        frame.commandBuffer,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT |
            (readable ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT),
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        2,
        toCopy);

    VkImageCopy region{};
    region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.srcSubresource.layerCount = 1;
    region.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.dstSubresource.layerCount = 1;
    region.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
    vkCmdCopyImage(
        frame.commandBuffer,
        hdr->image(),
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        grab->image(),
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1,
        &region);

    VkImageMemoryBarrier toSample[2]{};
    fillBarrier(
        toSample[0],
        hdr->image(),
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_TRANSFER_READ_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT);
    fillBarrier(
        toSample[1],
        grab->image(),
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT);
    vkCmdPipelineBarrier(
        frame.commandBuffer,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        2,
        toSample);

    m_sceneGrabReadable[m_frameIndex] = true;
    return true;
}

bool VulkanRenderSystem::drawHalfRes(VkCommandBuffer commandBuffer)
{
    if (!commandBuffer || !m_pipelines.halfComposite() || !m_pipelines.halfMinMax() || !m_pipelines.halfScene() ||
        !m_pipelines.depthResolve() || !m_targets.halfPass() || !m_targets.halfReady() ||
        !m_targets.depthResolveFramebuffer(m_frameIndex) || !m_targets.halfMinMaxFramebuffer(m_frameIndex) ||
        !m_targets.halfColorFramebuffer(m_frameIndex) || !m_targets.halfMinMaxView(m_frameIndex) ||
        !m_targets.halfColorView(m_frameIndex))
    {
        bool wanted = false;
        for (const TransparentDraw& draw : m_transparentDraws)
        {
            if (draw.halfRes && !draw.opaque && draw.mesh &&
                halfShaderShipped(halfResShaderName(draw.shader.c_str())))
            {
                wanted = true;
                break;
            }
        }
        if (wanted && !m_halfLogged)
        {
            m_halfLogged = true;
            logError("Half-res color target is missing; large particles stay full resolution");
        }
        return false;
    }

    bool wanted = false;
    for (const TransparentDraw& draw : m_transparentDraws)
    {
        if (!draw.halfRes || draw.opaque || !draw.mesh)
        {
            continue;
        }
        const char* halfName = halfResShaderName(draw.shader.c_str());
        if (!halfShaderShipped(halfName))
        {
            continue;
        }
        int blendMode = 0;
        if (draw.blend == TransparentBlend::Additive)
        {
            blendMode = 1;
        }
        else if (draw.blend == TransparentBlend::Emissive)
        {
            blendMode = 3;
        }
        if (m_pipelines.namedHalf(halfName, blendMode))
        {
            wanted = true;
            break;
        }
    }
    if (!wanted)
    {
        return false;
    }

    m_descriptors.writeHalfColor(m_frameIndex, m_targets.halfColorView(m_frameIndex));
    if (!m_descriptors.halfColorSet(m_frameIndex))
    {
        if (!m_halfLogged)
        {
            m_halfLogged = true;
            logError("Half-res composite descriptors are missing; large particles stay full resolution");
        }
        return false;
    }

    downsampleHalf(commandBuffer);

    const uint32_t halfW = m_targets.halfWidth();
    const uint32_t halfH = m_targets.halfHeight();
    VkClearValue clear{};
    clear.color = {{0.f, 0.f, 0.f, 0.f}};
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.halfPass();
    pass.framebuffer = m_targets.halfColorFramebuffer(m_frameIndex);
    pass.renderArea.extent = {halfW, halfH};
    pass.clearValueCount = 1;
    pass.pClearValues = &clear;
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport viewport{};
    viewport.y = static_cast<float>(halfH);
    viewport.width = static_cast<float>(halfW);
    viewport.height = -static_cast<float>(halfH);
    viewport.maxDepth = 1.f;
    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
    VkRect2D scissor{};
    scissor.extent = {halfW, halfH};
    vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

    const VkImageView minMaxView = m_targets.halfMinMaxView(m_frameIndex);
    const VkImageView sceneView = m_targets.halfSceneView(m_frameIndex);
    uint32_t slot = 0;
    uint32_t consumed = 0;
    for (TransparentDraw& draw : m_transparentDraws)
    {
        if (!draw.halfRes || draw.opaque || !draw.mesh || slot >= VulkanDescriptors::kHalfEffectSets)
        {
            continue;
        }
        const char* halfName = halfResShaderName(draw.shader.c_str());
        if (!halfShaderShipped(halfName))
        {
            continue;
        }
        // No half scene: keep the full-res draw, which samples the HDR copy.
        if (halfDistortionShader(halfName) && !sceneView)
        {
            continue;
        }
        int blendMode = 0;
        if (draw.blend == TransparentBlend::Additive)
        {
            blendMode = 1;
        }
        else if (draw.blend == TransparentBlend::Emissive)
        {
            blendMode = 3;
        }
        const VkPipeline pipeline = m_pipelines.namedHalf(halfName, blendMode);
        const VulkanGpuMesh* gpu = m_meshes ? m_meshes->get(*draw.mesh) : nullptr;
        if (!pipeline || !gpu || !gpu->valid())
        {
            continue;
        }
        Texture* sprite = draw.texture ? draw.texture : m_transparentSprite.get();
        if (!sprite)
        {
            sprite = m_white.get();
        }
        const VkDescriptorSet textures =
            m_descriptors.halfEffectSet(m_frameIndex, slot, sprite, sceneView, minMaxView, draw.second);
        if (!textures)
        {
            continue;
        }
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        TransparentPush push{};
        push.mvp = m_projection * m_view * draw.world;
        push.model = draw.world;
        push.color[0] = draw.color[0];
        push.color[1] = draw.color[1];
        push.color[2] = draw.color[2];
        push.color[3] = draw.color[3];
        push.invResolution[0] = 1.f / static_cast<float>(halfW);
        push.invResolution[1] = 1.f / static_cast<float>(halfH);
        push.camera[0] = m_cameraPos.x;
        push.camera[1] = m_cameraPos.y;
        push.camera[2] = m_cameraPos.z;
        push.camera[3] = 1.f;
        push.pad[0] = time();
        // The projection's vertical scale, for the ink line (outline_hull.vert).
        push.pad[1] = m_projection.m[5];
        push.dissolve = draw.dissolve;
        push.dissolveStyle = draw.dissolveStyle;
        dissolveSweepBounds(draw.mesh->bounds(), push.sweepMinY, push.sweepHeight);
        writeSpriteFx(
            push,
            draw.fx,
            !draw.opaque && draw.shader == "sprite_fx" && draw.blend == TransparentBlend::Multiply);
        vkCmdPushConstants(
            commandBuffer,
            m_pipelines.transparentLayout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(push),
            &push);
        const std::uint32_t skinOffset = draw.skinOffset;
        const VkDescriptorSet sets[] = {
            m_descriptors.frameSet(m_frameIndex), textures, m_descriptors.skinSet(m_frameIndex)};
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            m_pipelines.transparentLayout(),
            0,
            3,
            sets,
            1,
            &skinOffset);
        const VkBuffer vertexBuffers[] = {gpu->vertexBuffer(), gpu->skinBuffer()};
        const VkDeviceSize vertexOffsets[] = {0, 0};
        vkCmdBindVertexBuffers(commandBuffer, 0, 2, vertexBuffers, vertexOffsets);
        vkCmdBindIndexBuffer(commandBuffer, gpu->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(commandBuffer, draw.indexCount, 1, draw.indexOffset, 0, 0);
        recordIndexedDraw(m_frameStats.drawsTransparent, draw.indexCount);
        draw.halfConsumed = true;
        ++slot;
        ++consumed;
    }
    vkCmdEndRenderPass(commandBuffer);
    return consumed > 0;
}

void VulkanRenderSystem::drawReactiveFog(const ReactiveFogDraw& fog)
{
    if (!m_frameOpen || !m_fog.ready() || !fog.world)
    {
        return;
    }
    if (m_hasFrustum)
    {
        Matrix4 world;
        std::copy(fog.world, fog.world + 16, world.m);
        Aabb local;
        local.min = {-fog.extents[0], -fog.extents[1], -fog.extents[2]};
        local.max = {fog.extents[0], fog.extents[1] + fog.fogHeight, fog.extents[2]};
        local.empty = false;
        if (!frustumContains(m_frustum, transformAabb(world, local)))
        {
            recordFrustumCull();
            return;
        }
    }
    m_fog.queue(fog, m_frameIndex);
}

void VulkanRenderSystem::drawLiquidSurface(const LiquidSurfaceDraw& draw)
{
    if (m_frameOpen && m_liquid.ready() && m_compute.buffer(draw.cells) && draw.grid[0] > 0 && draw.grid[1] > 0 &&
        draw.grid[2] > 0)
    {
        m_liquidDraws.push_back(draw);
    }
}

void VulkanRenderSystem::drawTransparentPass()
{
    if (!m_frameOpen || (m_transparentDraws.empty() && !m_fog.hasWork() && m_liquidDraws.empty() && !m_virtualOverlay) ||
        !m_pipelines.transparent())
    {
        return;
    }
    // The liquid reads the picture as it is behind it, so the picture is copied first.
    std::vector<VulkanLiquidSurface::Draw> liquids;
    if (!m_liquidDraws.empty() && copySceneForDistortion())
    {
        Matrix4 invViewProj;
        std::memcpy(invViewProj.m, m_frameUbo.invViewProj, sizeof(invViewProj.m));
        const Matrix4 viewProj = invViewProj.inverse();
        FogBlock fogBlock;
        std::memcpy(fogBlock.v, m_frameUbo.fog, sizeof(fogBlock.v));
        // The shadow maps: the sun's, and every light's for a liquid that takes its point
        // and spot lights one by one.
        LiquidSunShadow sunShadow;
        {
            const int sun = static_cast<int>(m_frameUbo.lightCount[2]);
            const int slot = sun >= 0 && sun < kMaxLights ? m_shadowSlot[sun] : -1;
            sunShadow.phase = m_frameUbo.shadowParams[0];
            if (slot >= 0)
            {
                sunShadow.matrices = m_frameUbo.shadowMatrix[slot * 6];
                sunShadow.tiles = m_frameUbo.shadowTile[slot * 6];
                sunShadow.light = sun;
            }
            sunShadow.allMatrices = m_frameUbo.shadowMatrix[0];
            sunShadow.allTiles = m_frameUbo.shadowTile[0];
            sunShadow.slots = m_shadowSlot;
            sunShadow.slotCount = static_cast<int>(m_frameUbo.lightCount[0]);
        }
        for (const LiquidSurfaceDraw& draw : m_liquidDraws)
        {
            VulkanLiquidSurface::Draw made;
            made.cells = m_compute.buffer(draw.cells);
            made.block = fillLiquidSurfaceBlock(
                draw,
                invViewProj,
                viewProj,
                m_cameraPos,
                m_lights,
                static_cast<int>(m_frameUbo.lightCount[0]),
                ambient(),
                visualStyle(),
                fogBlock,
                sunShadow);
            liquids.push_back(made);
        }
    }
    m_liquidDraws.clear();

    // Emissive overlays draw first. Alpha and Multiply then sort far to near
    // inside the slots they already occupy. Additive and opaque keep their slots, but
    // for an additive draw tagged sorted, which sorts with them (TransparentSort.h).
    partitionEmissiveFirst(m_transparentDraws);
    sortTransparentByDistance(m_transparentDraws, [this](const TransparentDraw& draw) {
        const vector3 from = vector3{draw.world.m[12], draw.world.m[13], draw.world.m[14]} - m_cameraPos;
        return from.lengthSquared();
    });
    sortSpriteOrder(m_transparentDraws);

    bool sceneReady = false;
    for (const TransparentDraw& draw : m_transparentDraws)
    {
        if (shaderSamplesScene(draw.shader))
        {
            sceneReady = copySceneForDistortion();
            break;
        }
    }

    Frame& frame = m_frames[m_frameIndex];
    // Reactive fog: its own offscreen passes first (the particle half pass below reuses the
    // shared half target), composited first inside the transparent pass.
    if (m_fog.hasWork())
    {
        VulkanReactiveFog::Frame fogFrame;
        fogFrame.index = m_frameIndex;
        fogFrame.frameSet = m_descriptors.frameSet(m_frameIndex);
        fogFrame.shadowAtlas = m_targets.shadowAtlasView();
        fogFrame.shadowSampler = m_descriptors.shadowSampler();
        fogFrame.depth = m_targets.depthSampleView(m_frameIndex);
        fogFrame.halfWidth = m_targets.halfWidth();
        fogFrame.halfHeight = m_targets.halfHeight();
        fogFrame.viewProj = m_projection * m_view;
        fogFrame.cameraPos[0] = m_cameraPos.x;
        fogFrame.cameraPos[1] = m_cameraPos.y;
        fogFrame.cameraPos[2] = m_cameraPos.z;
        const std::uint64_t triangles = m_fog.recordOffscreen(frame.commandBuffer, fogFrame);
        if (triangles > 0)
        {
            ++m_frameStats.drawsTransparent;
            m_frameStats.triangles += static_cast<std::uint32_t>(triangles);
        }
    }
    const bool halfReady = drawHalfRes(frame.commandBuffer);
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.transparentPass();
    pass.framebuffer = m_targets.transparentFramebuffer(m_frameIndex);
    pass.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(frame.commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(frame.commandBuffer);
    m_fog.composite(frame.commandBuffer, m_frameIndex);
    if (!liquids.empty())
    {
        auto* grab = m_sceneGrab[m_frameIndex] ? static_cast<VulkanGpuTexture*>(m_sceneGrab[m_frameIndex]->gpu()) : nullptr;
        if (grab && grab->view())
        {
            m_liquid.record(
                frame.commandBuffer,
                m_frameIndex,
                grab->view(),
                m_targets.depthSampleView(m_frameIndex),
                m_targets.shadowAtlasView(),
                m_descriptors.shadowSampler(),
                m_shaftsFog[m_frameIndex] ? static_cast<VulkanGpuTexture*>(m_shaftsFog[m_frameIndex]->gpu())->view() : VK_NULL_HANDLE,
                liquids);
            recordPassDraw();
        }
    }
    if (halfReady)
    {
        const VkPipeline composite = m_pipelines.halfComposite();
        const VkDescriptorSet halfColor = m_descriptors.halfColorSet(m_frameIndex);
        if (composite && halfColor)
        {
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, composite);
            vkCmdBindDescriptorSets(
                frame.commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.tonemapLayout(),
                0,
                1,
                &halfColor,
                0,
                nullptr);
            vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
            recordPassDraw();
        }
    }

    if (m_virtualOverlay)
    {
        // The highlights and the dissolves' edges of the virtual geometry.
        if (const VkBuffer visible = m_compute.buffer(m_virtualDraw.visible))
        {
            pushVirtualOverlay(frame.commandBuffer, 10.f);
            m_virtual.drawOverlay(frame.commandBuffer, visible, m_virtualDraw.hardwareArgs);
            recordPassDraw();
        }
        m_virtualOverlay = false;
    }
    for (const TransparentDraw& draw : m_transparentDraws)
    {
        if (draw.halfConsumed || !draw.mesh)
        {
            continue;
        }
        const VulkanGpuMesh* gpu = m_meshes ? m_meshes->get(*draw.mesh) : nullptr;
        if (!gpu || !gpu->valid())
        {
            continue;
        }
        Texture* sprite = draw.texture ? draw.texture : m_transparentSprite.get();
        if (!sprite)
        {
            sprite = m_white.get();
        }
        VkDescriptorSet textures = VK_NULL_HANDLE;
        // Soft particles (particle.frag): a card's dissolve amount is its fade distance,
        // and its set carries the frame's depth. Without the set, no fade.
        // The same set carries a card's second texture; without the set, neither.
        bool soft = false;
        bool layered = false;
        if (draw.shader == "particle" && (draw.dissolve > 0.f || draw.second))
        {
            VkImageView depthView = draw.dissolve > 0.f ? m_targets.depthSampleView(m_frameIndex) : VK_NULL_HANDLE;
            textures = m_descriptors.softParticleSet(m_frameIndex, sprite, depthView, draw.second);
            if (!textures && depthView && draw.second)
            {
                // No depth to read this frame: the second texture alone.
                depthView = VK_NULL_HANDLE;
                textures = m_descriptors.softParticleSet(m_frameIndex, sprite, depthView, draw.second);
            }
            soft = textures != VK_NULL_HANDLE && depthView != VK_NULL_HANDLE;
            layered = textures != VK_NULL_HANDLE && draw.second != nullptr;
        }
        if (textures)
        {
            // The set is the card's own.
        }
        else if (sceneReady && shaderSamplesScene(draw.shader))
        {
            textures = m_descriptors.distortionSet(sprite, m_sceneGrab[m_frameIndex].get());
        }
        else if (sprite && sprite->gpu() && sprite->gpu()->sampler() == GpuSamplerMode::ClampNearest)
        {
            textures =
                m_descriptors.pixelMaterialSet(sprite, m_flatNormal.get(), scalarTexture(0.f), scalarTexture(1.f));
        }
        else
        {
            textures =
                m_descriptors.materialSet(sprite, m_flatNormal.get(), scalarTexture(0.f), scalarTexture(1.f));
        }
        if (!textures)
        {
            continue;
        }
        VkPipeline pipeline = m_pipelines.transparent();
        if (!draw.shader.empty())
        {
            int blendMode = 0;
            if (draw.opaque)
            {
                blendMode = 2;
            }
            else if (draw.blend == TransparentBlend::Additive)
            {
                blendMode = 1;
            }
            else if (draw.blend == TransparentBlend::Emissive)
            {
                blendMode = 3;
            }
            else if (draw.blend == TransparentBlend::Multiply)
            {
                blendMode = 4;
            }
            else if (draw.blend == TransparentBlend::Subtract)
            {
                blendMode = 5;
            }
            pipeline = m_pipelines.namedTransparent(draw.shader, blendMode);
            if (!pipeline)
            {
                if (draw.shader == "dissolve_edge" || draw.shader == "highlight" ||
                    draw.shader == "particle_multiply" || draw.shader == "water" || draw.shader == "sprite_fx" ||
                    draw.shader == "ghost" || draw.shader == "outline_hull")
                {
                    continue;
                }
                pipeline = m_pipelines.transparent();
            }
        }
        else if (draw.opaque && m_pipelines.transparentOpaque())
        {
            pipeline = m_pipelines.transparentOpaque();
        }
        else if (draw.blend == TransparentBlend::Additive && m_pipelines.transparentAdditive())
        {
            pipeline = m_pipelines.transparentAdditive();
        }
        else if (draw.blend == TransparentBlend::Emissive && m_pipelines.transparentEmissive())
        {
            pipeline = m_pipelines.transparentEmissive();
        }
        vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        TransparentPush push{};
        push.mvp = m_projection * m_view * draw.world;
        push.model = draw.world;
        push.color[0] = draw.color[0];
        push.color[1] = draw.color[1];
        push.color[2] = draw.color[2];
        push.color[3] = draw.color[3];
        if (GpuTexture* hdr = m_targets.hdr(m_frameIndex))
        {
            if (hdr->width() > 0 && hdr->height() > 0)
            {
                push.invResolution[0] = 1.f / static_cast<float>(hdr->width());
                push.invResolution[1] = 1.f / static_cast<float>(hdr->height());
            }
        }
        push.camera[0] = m_cameraPos.x;
        push.camera[1] = m_cameraPos.y;
        push.camera[2] = m_cameraPos.z;
        push.camera[3] = 1.f;
        push.pad[0] = time();
        push.dissolve = (draw.shader == "particle" && !soft) ? 0.f : draw.dissolve;
        push.dissolveStyle = draw.dissolveStyle;
        dissolveSweepBounds(draw.mesh->bounds(), push.sweepMinY, push.sweepHeight);
        writeSpriteFx(
            push,
            draw.fx,
            !draw.opaque && draw.shader == "sprite_fx" && draw.blend == TransparentBlend::Multiply);
        if (draw.shader == "particle" && !layered)
        {
            // No second texture bound: the card reads none (particle.frag).
            push.fx0[0] = 0.f;
        }
        if (draw.shader == "outline_hull")
        {
            // The projection's vertical scale (outline_hull.vert reads it at offset 156),
            // after writeSpriteFx, which puts its multiply flag in the same float. Without
            // it the hull pushes a vertex whose normal faces the camera the full width.
            push.pad[1] = m_projection.m[5];
        }
        vkCmdPushConstants(
            frame.commandBuffer,
            m_pipelines.transparentLayout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(push),
            &push);
        const std::uint32_t skinOffset = draw.skinOffset;
        const VkDescriptorSet sets[] = {
            m_descriptors.frameSet(m_frameIndex), textures, m_descriptors.skinSet(m_frameIndex)};
        vkCmdBindDescriptorSets(
            frame.commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            m_pipelines.transparentLayout(),
            0,
            3,
            sets,
            1,
            &skinOffset);
        const VkBuffer vertexBuffers[] = {gpu->vertexBuffer(), gpu->skinBuffer()};
        const VkDeviceSize vertexOffsets[] = {0, 0};
        vkCmdBindVertexBuffers(frame.commandBuffer, 0, 2, vertexBuffers, vertexOffsets);
        vkCmdBindIndexBuffer(frame.commandBuffer, gpu->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(frame.commandBuffer, draw.indexCount, 1, draw.indexOffset, 0, 0);
        recordIndexedDraw(
            draw.opaque ? m_frameStats.drawsOpaque : m_frameStats.drawsTransparent,
            draw.indexCount);
    }

    vkCmdEndRenderPass(frame.commandBuffer);
    // Over the line's depth, now written.
    drawHullMotion(frame.commandBuffer);

    // The passes after this one (the depth of field, the temporal resolve) sample
    // depthSample, which resolveDepthForLighting filled before the lighting. The ink line
    // wrote its depth since: resolve again, the camera depth read for it and then back to
    // the attachment this pass left it as.
    const bool inkLine = std::any_of(m_transparentDraws.begin(), m_transparentDraws.end(), [](const TransparentDraw& draw) {
        return !draw.halfConsumed && draw.shader == "outline_hull";
    });
    const VkImage depthImage = m_targets.depthImage(m_frameIndex);
    if (inkLine && depthImage && m_pipelines.depthResolve() && m_targets.depthResolveFramebuffer(m_frameIndex))
    {
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = depthImage;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;
        barrier.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        // Fragment shading before it too: depthSample, which the resolve writes, was read
        // by the passes before this one.
        vkCmdPipelineBarrier(
            frame.commandBuffer,
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
            0,
            0,
            nullptr,
            0,
            nullptr,
            1,
            &barrier);
        resolveDepthForLighting(frame.commandBuffer);
        barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.dstAccessMask =
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        vkCmdPipelineBarrier(
            frame.commandBuffer,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
            0,
            0,
            nullptr,
            0,
            nullptr,
            1,
            &barrier);
    }
}


void VulkanRenderSystem::drawUiPass(VkCommandBuffer commandBuffer)
{
    if (m_uiDraws.empty() || !m_pipelines.ui())
    {
        return;
    }

    const uint32_t fbW = m_swapchain.extent().width;
    const uint32_t fbH = m_swapchain.extent().height;

    auto setFullScissor = [&]() {
        VkRect2D full{};
        full.offset = {0, 0};
        full.extent = {fbW, fbH};
        vkCmdSetScissor(commandBuffer, 0, 1, &full);
    };

    auto applyUiScissor = [&](const UiDraw& draw) {
        if (!draw.scissor || draw.scissorW <= 0 || draw.scissorH <= 0)
        {
            setFullScissor();
            return;
        }
        // UiScissor is GL bottom-left; Vulkan scissor origin is top-left.
        int x = draw.scissorX;
        int w = draw.scissorW;
        int h = draw.scissorH;
        int yTop = static_cast<int>(fbH) - draw.scissorY - draw.scissorH;
        if (x < 0)
        {
            w += x;
            x = 0;
        }
        if (yTop < 0)
        {
            h += yTop;
            yTop = 0;
        }
        if (x + w > static_cast<int>(fbW))
        {
            w = static_cast<int>(fbW) - x;
        }
        if (yTop + h > static_cast<int>(fbH))
        {
            h = static_cast<int>(fbH) - yTop;
        }
        if (w <= 0 || h <= 0)
        {
            // Degenerate: empty scissor (nothing drawn).
            VkRect2D empty{};
            empty.offset = {0, 0};
            empty.extent = {0, 0};
            vkCmdSetScissor(commandBuffer, 0, 1, &empty);
            return;
        }
        VkRect2D scissor{};
        scissor.offset = {x, yTop};
        scissor.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h)};
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
    };

    for (const UiDraw& draw : m_uiDraws)
    {
        if (!draw.mesh)
        {
            continue;
        }
        const VulkanGpuMesh* gpu = m_meshes ? m_meshes->get(*draw.mesh) : nullptr;
        if (!gpu || !gpu->valid())
        {
            continue;
        }
        Texture* sprite = draw.texture ? draw.texture : m_white.get();
        if (!sprite)
        {
            continue;
        }
        // UI ClampLinear sampler comes from uiMaterialSet (m_uiSampler), not image allocate.
        const VkDescriptorSet textures =
            m_descriptors.uiMaterialSet(sprite, m_flatNormal.get(), scalarTexture(0.f), scalarTexture(1.f));
        if (!textures)
        {
            continue;
        }
        applyUiScissor(draw);
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.ui());
        // Vertex reads mvp+color (80 bytes). Fragment reads time at 80 and the fx block at 96.
        struct UiPush
        {
            Matrix4 mvp;
            float color[4];
            float time = 0.f;
            float pad[3]{};
            float fxColor[4]{};
            float fx0[4]{};
            float fx1[4]{};
            float fx2[4]{};
        };
        static_assert(offsetof(UiPush, time) == 80);
        static_assert(offsetof(UiPush, fxColor) == 96);
        static_assert(offsetof(UiPush, fx0) == 112);
        static_assert(offsetof(UiPush, fx1) == 128);
        static_assert(offsetof(UiPush, fx2) == 144);
        static_assert(sizeof(UiPush) == 160);
        UiPush push{};
        push.mvp = draw.canvasProj;
        push.color[0] = 1.f;
        push.color[1] = 1.f;
        push.color[2] = 1.f;
        push.color[3] = 1.f;
        push.time = time();
        for (int i = 0; i < 4; ++i)
        {
            push.fxColor[i] = draw.fx.color[i];
            push.fx0[i] = draw.fx.op[0][i];
            push.fx1[i] = draw.fx.op[1][i];
            push.fx2[i] = draw.fx.op[2][i];
        }
        vkCmdPushConstants(
            commandBuffer,
            m_pipelines.uiLayout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(push),
            &push);
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            m_pipelines.uiLayout(),
            0,
            1,
            &textures,
            0,
            nullptr);
        const VkDeviceSize offset = 0;
        const VkBuffer vertexBuffer = gpu->vertexBuffer();
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, &vertexBuffer, &offset);
        vkCmdBindIndexBuffer(commandBuffer, gpu->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(commandBuffer, draw.mesh->indexCount(), 1, 0, 0, 0);
        recordIndexedDraw(m_frameStats.drawsUi, draw.mesh->indexCount());
    }

    // Always restore full extent after UI DCs.
    setFullScissor();
}
void VulkanRenderSystem::drawSkinScatter(VkCommandBuffer commandBuffer)
{
    if (!m_skinQueued || !commandBuffer || !m_pipelines.skinScatter() || !m_pipelines.screenBounceLayout() ||
        !m_targets.skinPass() || !m_targets.lightingFramebuffer(m_frameIndex))
    {
        return;
    }
    const VkDescriptorSet debugSet = m_descriptors.debugSet(m_frameIndex);
    if (!debugSet || !copySceneForDistortion())
    {
        return;
    }
    auto* grab = static_cast<VulkanGpuTexture*>(m_sceneGrab[m_frameIndex] ? m_sceneGrab[m_frameIndex]->gpu() : nullptr);
    if (!grab || !grab->view())
    {
        return;
    }
    m_descriptors.writeSkinLit(m_frameIndex, grab->view());
    const VkDescriptorSet litSet = m_descriptors.skinLitSet(m_frameIndex);
    if (!litSet)
    {
        return;
    }

    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = m_targets.skinPass();
    begin.framebuffer = m_targets.lightingFramebuffer(m_frameIndex);
    begin.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(commandBuffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.skinScatter());
    const VkDescriptorSet sets[] = {debugSet, litSet};
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        m_pipelines.screenBounceLayout(),
        0,
        2,
        sets,
        0,
        nullptr);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);
}

bool VulkanRenderSystem::ensureIndirectTargets()
{
    if (!m_frameOpen || !m_textureFactory || !m_targets.halfPass() || !m_device.device())
    {
        return false;
    }
    auto* hdr = static_cast<VulkanGpuTexture*>(m_targets.hdr(m_frameIndex));
    if (!hdr || hdr->width() <= 0 || hdr->height() <= 0)
    {
        return false;
    }
    const int width = halfExtent(hdr->width());
    const int height = halfExtent(hdr->height());
    Texture* current = m_indirect[m_frameIndex].get();
    Texture* history = m_indirectHistory[m_frameIndex].get();
    if (current && history && current->width() == width && current->height() == height &&
        history->width() == width && m_indirectFb[m_frameIndex])
    {
        return true;
    }

    if (m_indirectFb[m_frameIndex])
    {
        vkDestroyFramebuffer(m_device.device(), m_indirectFb[m_frameIndex], nullptr);
        m_indirectFb[m_frameIndex] = VK_NULL_HANDLE;
    }
    if (current)
    {
        forgetTexture(current);
        m_indirect[m_frameIndex].reset();
    }
    if (history)
    {
        forgetTexture(history);
        m_indirectHistory[m_frameIndex].reset();
    }
    m_indirectValid[m_frameIndex] = false;
    m_indirectHistReadable[m_frameIndex] = false;

    auto alloc = [&](std::unique_ptr<Texture>& slot, GpuTextureUsage usage) -> bool {
        std::unique_ptr<GpuTexture> gpu(m_textureFactory->create(usage, GpuTextureAccess::Dynamic));
        if (!gpu || !gpu->allocate(width, height, GpuTextureFormat::RGBA16F, nullptr, GpuSamplerMode::ClampLinear))
        {
            return false;
        }
        slot = std::make_unique<Texture>(std::move(gpu), PixelFormat::RGBA8Unorm);
        return slot->gpu() != nullptr;
    };
    if (!alloc(m_indirect[m_frameIndex], GpuTextureUsage::ColorTarget) ||
        !alloc(m_indirectHistory[m_frameIndex], GpuTextureUsage::Sampled))
    {
        if (m_indirect[m_frameIndex])
        {
            forgetTexture(m_indirect[m_frameIndex].get());
            m_indirect[m_frameIndex].reset();
        }
        if (m_indirectHistory[m_frameIndex])
        {
            forgetTexture(m_indirectHistory[m_frameIndex].get());
            m_indirectHistory[m_frameIndex].reset();
        }
        return false;
    }

    auto* irr = static_cast<VulkanGpuTexture*>(m_indirect[m_frameIndex]->gpu());
    if (!irr || !irr->view())
    {
        return false;
    }
    VkImageView attachment = irr->view();
    VkFramebufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    info.renderPass = m_targets.halfPass();
    info.attachmentCount = 1;
    info.pAttachments = &attachment;
    info.width = static_cast<uint32_t>(width);
    info.height = static_cast<uint32_t>(height);
    info.layers = 1;
    if (!vkCheck(
            vkCreateFramebuffer(m_device.device(), &info, nullptr, &m_indirectFb[m_frameIndex]),
            "vkCreateFramebuffer(indirect)"))
    {
        m_indirectFb[m_frameIndex] = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

void VulkanRenderSystem::drawIndirect(VkCommandBuffer commandBuffer)
{
    if (!visualStyleHasIndirect(visualStyle()) || indirectBounces() <= 0)
    {
        return;
    }
    const VkDescriptorSet frameSet = m_descriptors.frameSet(m_frameIndex);
    const VkDescriptorSet debugSet = m_descriptors.debugSet(m_frameIndex);
    if (!commandBuffer || !frameSet || !debugSet || !m_pipelines.indirectTrace() ||
        !m_pipelines.indirectApply() || !m_pipelines.indirectTraceLayout() || !m_pipelines.indirectApplyLayout() ||
        !m_targets.bloomHdrLoadFramebuffer(m_frameIndex) || !m_targets.bloomLoadPass() || !copySceneForDistortion() ||
        !ensureIndirectTargets())
    {
        if (!m_indirectLogged)
        {
            m_indirectLogged = true;
            logError("Indirect light is missing; Disney stays on the direct lights");
        }
        return;
    }
    auto* grab = static_cast<VulkanGpuTexture*>(m_sceneGrab[m_frameIndex] ? m_sceneGrab[m_frameIndex]->gpu() : nullptr);
    auto* irr = static_cast<VulkanGpuTexture*>(m_indirect[m_frameIndex] ? m_indirect[m_frameIndex]->gpu() : nullptr);
    auto* hist = static_cast<VulkanGpuTexture*>(
        m_indirectHistory[m_frameIndex] ? m_indirectHistory[m_frameIndex]->gpu() : nullptr);
    if (!grab || !grab->view() || !irr || !irr->view() || !irr->image() || !hist || !hist->view() || !hist->image())
    {
        if (!m_indirectLogged)
        {
            m_indirectLogged = true;
            logError("Indirect light is missing; Disney stays on the direct lights");
        }
        return;
    }

    m_descriptors.writeLitBounce(m_frameIndex, grab->view());
    m_descriptors.writeIndirectHist(m_frameIndex, hist->view());
    m_descriptors.writeIndirectIrr(m_frameIndex, irr->view());
    const VkDescriptorSet litSet = m_descriptors.litBounceSet(m_frameIndex);
    const VkDescriptorSet histSet = m_descriptors.indirectHistSet(m_frameIndex);
    const VkDescriptorSet irrSet = m_descriptors.indirectIrrSet(m_frameIndex);
    if (!litSet || !histSet || !irrSet)
    {
        if (!m_indirectLogged)
        {
            m_indirectLogged = true;
            logError("Indirect light is missing; Disney stays on the direct lights");
        }
        return;
    }

    auto fillBarrier = [](VkImageMemoryBarrier& barrier,
                          VkImage image,
                          VkImageLayout oldLayout,
                          VkImageLayout newLayout,
                          VkAccessFlags srcAccess,
                          VkAccessFlags dstAccess) {
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = oldLayout;
        barrier.newLayout = newLayout;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;
        barrier.srcAccessMask = srcAccess;
        barrier.dstAccessMask = dstAccess;
    };

    if (!m_indirectHistReadable[m_frameIndex])
    {
        VkImageMemoryBarrier toClear{};
        fillBarrier(toClear, hist->image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        vkCmdPipelineBarrier(
            commandBuffer,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,
            0,
            nullptr,
            0,
            nullptr,
            1,
            &toClear);
        VkClearColorValue zero{};
        VkImageSubresourceRange range{};
        range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        range.levelCount = 1;
        range.layerCount = 1;
        vkCmdClearColorImage(commandBuffer, hist->image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
        VkImageMemoryBarrier toSample{};
        fillBarrier(
            toSample,
            hist->image(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT);
        vkCmdPipelineBarrier(
            commandBuffer,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0,
            0,
            nullptr,
            0,
            nullptr,
            1,
            &toSample);
        m_indirectHistReadable[m_frameIndex] = true;
    }

    const int width = m_indirect[m_frameIndex]->width();
    const int height = m_indirect[m_frameIndex]->height();
    const int bounces = indirectBounces();
    const float metallic = visualStyleIndirectUsesMetallic(visualStyle()) ? 1.f : 0.f;
    VkClearValue clear{};
    clear.color = {{0.f, 0.f, 0.f, 0.f}};
    for (int pass = 0; pass < bounces; ++pass)
    {
        if (pass > 0)
        {
            // The previous pass left this image readable. halfPass starts from UNDEFINED, which
            // accepts any layout, but a barrier cannot transition to UNDEFINED: move the image
            // to the layout the pass writes, which also orders that write after the last read.
            VkImageMemoryBarrier reuse{};
            fillBarrier(
                reuse,
                irr->image(),
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_ACCESS_SHADER_READ_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
            vkCmdPipelineBarrier(
                commandBuffer,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                0,
                0,
                nullptr,
                0,
                nullptr,
                1,
                &reuse);
        }
        VkRenderPassBeginInfo trace{};
        trace.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        trace.renderPass = m_targets.halfPass();
        trace.framebuffer = m_indirectFb[m_frameIndex];
        trace.renderArea.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
        trace.clearValueCount = 1;
        trace.pClearValues = &clear;
        vkCmdBeginRenderPass(commandBuffer, &trace, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport viewport{};
        viewport.y = static_cast<float>(height);
        viewport.width = static_cast<float>(width);
        viewport.height = -static_cast<float>(height);
        viewport.maxDepth = 1.f;
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        VkRect2D scissor{};
        scissor.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.indirectTrace());
        const VkDescriptorSet traceSets[] = {frameSet, debugSet, litSet, histSet};
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            m_pipelines.indirectTraceLayout(),
            0,
            4,
            traceSets,
            0,
            nullptr);
        struct TracePush
        {
            float params[4];
        };
        static_assert(sizeof(TracePush) == 16, "indirect trace push");
        TracePush push{};
        push.params[0] = pass == 0 ? 0.f : 1.f;
        push.params[1] = metallic;
        push.params[2] = kIndirectDistance;
        vkCmdPushConstants(
            commandBuffer, m_pipelines.indirectTraceLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        recordPassDraw();
        vkCmdEndRenderPass(commandBuffer);
        if (pass + 1 >= bounces)
        {
            break;
        }

        VkImageMemoryBarrier toCopy[2]{};
        fillBarrier(
            toCopy[0],
            irr->image(),
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_ACCESS_TRANSFER_READ_BIT);
        fillBarrier(
            toCopy[1],
            hist->image(),
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_ACCESS_SHADER_READ_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT);
        vkCmdPipelineBarrier(
            commandBuffer,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,
            0,
            nullptr,
            0,
            nullptr,
            2,
            toCopy);
        VkImageCopy region{};
        region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.srcSubresource.layerCount = 1;
        region.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.dstSubresource.layerCount = 1;
        region.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
        vkCmdCopyImage(
            commandBuffer,
            irr->image(),
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            hist->image(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1,
            &region);
        VkImageMemoryBarrier toSample[2]{};
        fillBarrier(
            toSample[0],
            irr->image(),
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_READ_BIT,
            VK_ACCESS_SHADER_READ_BIT);
        fillBarrier(
            toSample[1],
            hist->image(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT);
        vkCmdPipelineBarrier(
            commandBuffer,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0,
            0,
            nullptr,
            0,
            nullptr,
            2,
            toSample);
    }

    VkRenderPassBeginInfo apply{};
    apply.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    apply.renderPass = m_targets.bloomLoadPass();
    apply.framebuffer = m_targets.bloomHdrLoadFramebuffer(m_frameIndex);
    apply.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(commandBuffer, &apply, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.indirectApply());
    const VkDescriptorSet applySets[] = {debugSet, irrSet};
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        m_pipelines.indirectApplyLayout(),
        0,
        2,
        applySets,
        0,
        nullptr);
    const float applyParams[4] = {visualStyleIndirectUsesMetallic(visualStyle()) ? 1.f : 0.f, 0.f, 0.f, 0.f};
    vkCmdPushConstants(
        commandBuffer,
        m_pipelines.indirectApplyLayout(),
        VK_SHADER_STAGE_FRAGMENT_BIT,
        0,
        sizeof(applyParams),
        applyParams);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);

    m_indirectPrev[m_frameIndex] = m_projection * m_view;
    m_indirectValid[m_frameIndex] = true;
}

void VulkanRenderSystem::drawDistanceFog(VkCommandBuffer commandBuffer)
{
    if (!fog().enabled || !commandBuffer || !m_pipelines.distanceFog() || !m_targets.bloomHdrLoadFramebuffer(m_frameIndex))
    {
        return;
    }
    const VkDescriptorSet frameSet = m_descriptors.frameSet(m_frameIndex);
    const VkDescriptorSet debugSet = m_descriptors.debugSet(m_frameIndex);
    if (!frameSet || !debugSet)
    {
        return;
    }
    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = m_targets.bloomLoadPass();
    begin.framebuffer = m_targets.bloomHdrLoadFramebuffer(m_frameIndex);
    begin.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(commandBuffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.distanceFog());
    const VkDescriptorSet sets[] = {frameSet, debugSet};
    vkCmdBindDescriptorSets(
        commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.lightingLayout(), 0, 2, sets, 0, nullptr);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);
}

bool VulkanRenderSystem::ensureShaftTargets()
{
    if (!m_frameOpen || !m_textureFactory || !m_targets.halfPairPass() || !m_device.device())
    {
        return false;
    }
    auto* hdr = static_cast<VulkanGpuTexture*>(m_targets.hdr(m_frameIndex));
    if (!hdr || hdr->width() <= 0 || hdr->height() <= 0)
    {
        return false;
    }
    const int width = halfExtent(hdr->width());
    const int height = halfExtent(hdr->height());
    // No frame marches while one of them is without its picture: the frames in flight take
    // turns, and what one drew and the next did not would flicker.
    if (std::any_of(m_shaftsFogStale.begin(), m_shaftsFogStale.end(), [](bool stale) { return stale; }))
    {
        return false;
    }
    // The fog's own picture is made with the targets (ensureFogPictures), at this size.
    auto* fogPicture = static_cast<VulkanGpuTexture*>(m_shaftsFog[m_frameIndex] ? m_shaftsFog[m_frameIndex]->gpu() : nullptr);
    if (!fogPicture || !fogPicture->view() || m_shaftsFog[m_frameIndex]->width() != width ||
        m_shaftsFog[m_frameIndex]->height() != height)
    {
        return false;
    }
    Texture* current = m_shafts[m_frameIndex].get();
    if (current && current->width() == width && current->height() == height && m_shaftsFb[m_frameIndex])
    {
        return true;
    }
    if (m_shaftsFb[m_frameIndex])
    {
        vkDestroyFramebuffer(m_device.device(), m_shaftsFb[m_frameIndex], nullptr);
        m_shaftsFb[m_frameIndex] = VK_NULL_HANDLE;
    }
    if (current)
    {
        forgetTexture(current);
        m_shafts[m_frameIndex].reset();
    }
    std::unique_ptr<GpuTexture> gpu(m_textureFactory->create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
    if (!gpu || !gpu->allocate(width, height, GpuTextureFormat::RGBA16F, nullptr, GpuSamplerMode::ClampNearest))
    {
        return false;
    }
    m_shafts[m_frameIndex] = std::make_unique<Texture>(std::move(gpu), PixelFormat::RGBA8Unorm);
    auto* target = static_cast<VulkanGpuTexture*>(m_shafts[m_frameIndex]->gpu());
    if (!target || !target->view())
    {
        forgetTexture(m_shafts[m_frameIndex].get());
        m_shafts[m_frameIndex].reset();
        return false;
    }
    const VkImageView attachments[2] = {target->view(), fogPicture->view()};
    VkFramebufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    info.renderPass = m_targets.halfPairPass();
    info.attachmentCount = 2;
    info.pAttachments = attachments;
    info.width = static_cast<uint32_t>(width);
    info.height = static_cast<uint32_t>(height);
    info.layers = 1;
    if (!vkCheck(
            vkCreateFramebuffer(m_device.device(), &info, nullptr, &m_shaftsFb[m_frameIndex]),
            "vkCreateFramebuffer(shafts)"))
    {
        m_shaftsFb[m_frameIndex] = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

void VulkanRenderSystem::prepareLightShafts()
{
    m_shaftsReady = false;
    m_shaftsBlock = LightShaftBlock{};
    m_frameUbo.fog[6][3] = 0.f;
    // The fog's shade and the lamps' light in it are this march's too: off or not, the block
    // says whether there is anything to walk.
    if (!lightShaftsWanted(lightShafts(), fog()))
    {
        return;
    }
    const int lightCount = static_cast<int>(m_frameUbo.lightCount[0]);
    const int sun = static_cast<int>(m_frameUbo.lightCount[2]);
    const int slot = sun >= 0 && sun < kMaxLights ? m_shadowSlot[sun] : -1;
    // The sky occluder's map: the frame's sky block holds its index plus one (setSkyOccluder).
    const int skyMap = static_cast<int>(m_frameUbo.sky[3][3] + 0.5f) - 1;
    m_shaftsBlock = buildLightShaftBlock(
        lightShafts(),
        fog(),
        m_lights,
        lightCount,
        sun,
        slot,
        skyMap,
        m_cameraPos,
        shadowFilterPhase(taaActive(), m_taaFrame));
    if (!lightShaftsOn(m_shaftsBlock))
    {
        return;
    }
    if (!m_descriptors.frameSet(m_frameIndex) || !m_descriptors.debugSet(m_frameIndex) || !m_pipelines.shaftsMarch() ||
        !m_pipelines.shaftsApply() || !m_targets.bloomHdrLoadFramebuffer(m_frameIndex) || !m_targets.bloomLoadPass() ||
        !ensureShaftTargets())
    {
        if (!m_shaftsLogged)
        {
            m_shaftsLogged = true;
            logError("Light shafts are missing; the scene draws without them");
        }
        return;
    }
    m_shaftsReady = true;
    // The march's second picture is the fog's own, for what is drawn in front after it: the
    // frame block says the frame has one (Fog.h, setFogPicture).
    m_frameUbo.fog[6][3] = lightShaftsFogPicture(m_shaftsBlock) && m_frameUbo.fog[0][0] > 0.5f ? 1.f : 0.f;
}

void VulkanRenderSystem::drawLightShafts(VkCommandBuffer commandBuffer)
{
    // Here and not sooner: the shadow pass has said where the sky occluder's map is.
    const float sent = m_frameUbo.fog[6][3];
    prepareLightShafts();
    if (m_frameUbo.fog[6][3] != sent && m_frameIndex < kMaxFrames && m_frames[m_frameIndex].ubo)
    {
        // The frame block was sent before the passes, saying something else of the picture:
        // again, for the transparent draws that follow. It is read when the frame's commands
        // run.
        m_frames[m_frameIndex].ubo->write(&m_frameUbo, sizeof(FrameUBO));
    }
    if (!m_shaftsReady || !commandBuffer)
    {
        return;
    }
    const LightShaftBlock& block = m_shaftsBlock;
    const VkDescriptorSet frameSet = m_descriptors.frameSet(m_frameIndex);
    const VkDescriptorSet debugSet = m_descriptors.debugSet(m_frameIndex);
    auto* target = static_cast<VulkanGpuTexture*>(m_shafts[m_frameIndex]->gpu());
    m_descriptors.writeShafts(m_frameIndex, target->view());
    const VkDescriptorSet shaftsSet = m_descriptors.shaftsSet(m_frameIndex);
    if (!shaftsSet)
    {
        return;
    }

    // The march, at half size, as the indirect trace draws (a flipped viewport, the
    // G-buffer read at the same uv).
    const int width = m_shafts[m_frameIndex]->width();
    const int height = m_shafts[m_frameIndex]->height();
    VkClearValue clear[2]{};
    clear[0].color = {{0.f, 0.f, 0.f, 0.f}};
    clear[1].color = {{0.f, 0.f, 0.f, 0.f}};
    VkRenderPassBeginInfo march{};
    march.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    march.renderPass = m_targets.halfPairPass();
    march.framebuffer = m_shaftsFb[m_frameIndex];
    march.renderArea.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
    march.clearValueCount = 2;
    march.pClearValues = clear;
    vkCmdBeginRenderPass(commandBuffer, &march, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{};
    viewport.y = static_cast<float>(height);
    viewport.width = static_cast<float>(width);
    viewport.height = -static_cast<float>(height);
    viewport.maxDepth = 1.f;
    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
    VkRect2D scissor{};
    scissor.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
    vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.shaftsMarch());
    const VkDescriptorSet marchSets[] = {frameSet, debugSet};
    vkCmdBindDescriptorSets(
        commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.shaftsMarchLayout(), 0, 2, marchSets, 0, nullptr);
    vkCmdPushConstants(
        commandBuffer, m_pipelines.shaftsMarchLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(block.v), block.v);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);
    m_shaftsFogReadable[m_frameIndex] = true;

    // The upsample, added to the HDR.
    VkRenderPassBeginInfo apply{};
    apply.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    apply.renderPass = m_targets.bloomLoadPass();
    apply.framebuffer = m_targets.bloomHdrLoadFramebuffer(m_frameIndex);
    apply.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(commandBuffer, &apply, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.shaftsApply());
    const VkDescriptorSet applySets[] = {frameSet, debugSet, shaftsSet};
    vkCmdBindDescriptorSets(
        commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.shaftsApplyLayout(), 0, 3, applySets, 0, nullptr);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);
}

void VulkanRenderSystem::drawScreenReflection(VkCommandBuffer commandBuffer)
{
    if (!commandBuffer || !m_pipelines.screenReflect() || !m_pipelines.screenReflectLayout() ||
        !m_targets.bloomHdrLoadFramebuffer(m_frameIndex))
    {
        return;
    }
    const VkDescriptorSet frameSet = m_descriptors.frameSet(m_frameIndex);
    const VkDescriptorSet debugSet = m_descriptors.debugSet(m_frameIndex);
    if (!frameSet || !debugSet || !copySceneForDistortion())
    {
        return;
    }
    auto* grab = static_cast<VulkanGpuTexture*>(m_sceneGrab[m_frameIndex] ? m_sceneGrab[m_frameIndex]->gpu() : nullptr);
    if (!grab || !grab->view())
    {
        return;
    }
    m_descriptors.writeReflectLit(m_frameIndex, grab->view());
    const VkDescriptorSet litSet = m_descriptors.reflectLitSet(m_frameIndex);
    if (!litSet)
    {
        return;
    }

    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = m_targets.bloomLoadPass();
    begin.framebuffer = m_targets.bloomHdrLoadFramebuffer(m_frameIndex);
    begin.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(commandBuffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.screenReflect());
    const VkDescriptorSet sets[] = {frameSet, debugSet, litSet};
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        m_pipelines.screenReflectLayout(),
        0,
        3,
        sets,
        0,
        nullptr);
    const Matrix4 viewProj = m_projection * m_view;
    vkCmdPushConstants(
        commandBuffer,
        m_pipelines.screenReflectLayout(),
        VK_SHADER_STAGE_FRAGMENT_BIT,
        0,
        sizeof(viewProj),
        viewProj.m);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);
}

void VulkanRenderSystem::drawBloomPass()
{
    if (!m_targets.bloomReady() || !m_pipelines.bloomPrefilter())
    {
        return;
    }

    Frame& frame = m_frames[m_frameIndex];
    VkCommandBuffer cmd = frame.commandBuffer;
    const uint32_t levels = static_cast<uint32_t>(m_targets.bloomLevels());

    struct BloomPC
    {
        float params0[4];
        float params1[4];
    };

    const BloomSettings& bloomOpt = bloomSettings();
    auto pushPc = [&](float texelX, float texelY, float flipY) {
        BloomPC pc{};
        pc.params0[0] = texelX;
        pc.params0[1] = texelY;
        pc.params0[2] = bloomOpt.threshold;
        pc.params0[3] = bloomOpt.knee;
        pc.params1[0] = bloomOpt.clamp;
        pc.params1[1] = bloomOpt.strength;
        pc.params1[2] = 0.f;
        pc.params1[3] = flipY;
        vkCmdPushConstants(
            cmd, m_pipelines.bloomLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    };

    auto setViewport = [&](uint32_t w, uint32_t h) {
        VkViewport vp{};
        vp.width = static_cast<float>(w);
        vp.height = static_cast<float>(h);
        vp.maxDepth = 1.f;
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D scissor{};
        scissor.extent = {w, h};
        vkCmdSetScissor(cmd, 0, 1, &scissor);
    };

    auto beginClear = [&](VkFramebuffer fb, uint32_t w, uint32_t h) {
        VkClearValue clear{};
        clear.color = {{0.f, 0.f, 0.f, 0.f}};
        VkRenderPassBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        begin.renderPass = m_targets.bloomClearPass();
        begin.framebuffer = fb;
        begin.renderArea.extent = {w, h};
        begin.clearValueCount = 1;
        begin.pClearValues = &clear;
        vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
        setViewport(w, h);
    };

    auto beginLoad = [&](VkFramebuffer fb, uint32_t w, uint32_t h) {
        VkRenderPassBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        begin.renderPass = m_targets.bloomLoadPass();
        begin.framebuffer = fb;
        begin.renderArea.extent = {w, h};
        vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
        setViewport(w, h);
    };

    const uint32_t hdrW = m_renderExtent.width;
    const uint32_t hdrH = m_renderExtent.height;

    // HDR is stored with the top of the scene at uv.y = 0 (negative viewport).
    // This pass uses a positive viewport, so sampling with a Y flip mirrors the
    // glow and bright particles show up a second time on the opposite side.
    beginClear(
        m_targets.bloomClearFramebuffer(m_frameIndex, 0),
        m_targets.bloomWidth(0),
        m_targets.bloomHeight(0));
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.bloomPrefilter());
    VkDescriptorSet hdrSample = m_descriptors.bloomHdrSampleSet(m_frameIndex);
    vkCmdBindDescriptorSets(
        cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.bloomLayout(), 0, 1, &hdrSample, 0, nullptr);
    pushPc(1.f / static_cast<float>(hdrW), 1.f / static_cast<float>(hdrH), 0.f);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(cmd);

    // 2) Downsample chain (no Y flip — bloom UV space).
    for (uint32_t i = 1; i < levels; ++i)
    {
        const uint32_t src = i - 1;
        beginClear(
            m_targets.bloomClearFramebuffer(m_frameIndex, i),
            m_targets.bloomWidth(i),
            m_targets.bloomHeight(i));
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.bloomDownsample());
        VkDescriptorSet srcSet = m_descriptors.bloomMipSet(m_frameIndex, src);
        vkCmdBindDescriptorSets(
            cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.bloomLayout(), 0, 1, &srcSet, 0, nullptr);
        pushPc(
            1.f / static_cast<float>(m_targets.bloomWidth(src)),
            1.f / static_cast<float>(m_targets.bloomHeight(src)),
            0.f);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        recordPassDraw();
        vkCmdEndRenderPass(cmd);
    }

    // 3) Progressive additive upsample into higher mips.
    for (int i = static_cast<int>(levels) - 2; i >= 0; --i)
    {
        const uint32_t level = static_cast<uint32_t>(i);
        const uint32_t src = level + 1;
        beginLoad(
            m_targets.bloomLoadFramebuffer(m_frameIndex, level),
            m_targets.bloomWidth(level),
            m_targets.bloomHeight(level));
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.bloomUpsampleAdd());
        VkDescriptorSet srcSet = m_descriptors.bloomMipSet(m_frameIndex, src);
        vkCmdBindDescriptorSets(
            cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.bloomLayout(), 0, 1, &srcSet, 0, nullptr);
        pushPc(
            1.f / static_cast<float>(m_targets.bloomWidth(src)),
            1.f / static_cast<float>(m_targets.bloomHeight(src)),
            0.f);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        recordPassDraw();
        vkCmdEndRenderPass(cmd);
    }

    // 4) hdr += bloom0 * strength
    beginLoad(m_targets.bloomHdrLoadFramebuffer(m_frameIndex), hdrW, hdrH);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.bloomCombine());
    VkDescriptorSet bloom0 = m_descriptors.bloomMipSet(m_frameIndex, 0);
    vkCmdBindDescriptorSets(
        cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.bloomLayout(), 0, 1, &bloom0, 0, nullptr);
    pushPc(1.f / static_cast<float>(m_targets.bloomWidth(0)), 1.f / static_cast<float>(m_targets.bloomHeight(0)), 0.f);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(cmd);
}

void VulkanRenderSystem::resolveDepthForLighting(VkCommandBuffer commandBuffer)
{
    if (!m_pipelines.depthResolve() || !m_targets.depthResolveFramebuffer(m_frameIndex))
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Depth resolve is missing; lighting will sample an empty depth image");
        }
        return;
    }

    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.depthResolvePass();
    pass.framebuffer = m_targets.depthResolveFramebuffer(m_frameIndex);
    pass.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.depthResolve());
    const VkDescriptorSet sets[] = {m_descriptors.frameSet(m_frameIndex), m_descriptors.debugSet(m_frameIndex)};
    vkCmdBindDescriptorSets(
        commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.lightingLayout(), 0, 2, sets, 0, nullptr);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);
}

void VulkanRenderSystem::drawExposureMeter(VkCommandBuffer commandBuffer)
{
    const uint32_t frame = m_frameIndex;
    const int read = m_targets.exposureReadSlot(frame);
    const int write = 1 - read;
    const VkImage readImage = m_targets.exposureImage(frame, read);
    const VkImage writeImage = m_targets.exposureImage(frame, write);
    const VkImageView readView = m_targets.exposureView(frame, read);
    const VkImageView writeView = m_targets.exposureView(frame, write);
    if (!readImage || !writeImage || !readView || !writeView || !m_descriptors.exposureSet(frame))
    {
        return;
    }

    if (!m_targets.exposureReady(frame, read) && m_targets.exposureClearPass() &&
        m_targets.exposureClearFramebuffer(frame, read))
    {
        VkClearValue clear{};
        clear.color.float32[0] = 1.f;
        clear.color.float32[3] = 1.f;
        VkRenderPassBeginInfo clearPass{};
        clearPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        clearPass.renderPass = m_targets.exposureClearPass();
        clearPass.framebuffer = m_targets.exposureClearFramebuffer(frame, read);
        clearPass.renderArea.extent = {3, 1};
        clearPass.clearValueCount = 1;
        clearPass.pClearValues = &clear;
        vkCmdBeginRenderPass(commandBuffer, &clearPass, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdEndRenderPass(commandBuffer);
        m_targets.setExposureReady(frame, read, true);
    }

    const VkPipeline pipeline = m_pipelines.exposureMeter();
    if (!pipeline || !m_targets.exposurePass() || !m_targets.exposureFramebuffer(frame, write))
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Exposure meter pipeline failed; exposure stays 1");
        }
        m_descriptors.writeExposure(frame, readView, readView);
        return;
    }

    const bool writeReady = m_targets.exposureReady(frame, write);
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = writeReady ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = writeImage;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    barrier.srcAccessMask = writeReady ? VK_ACCESS_SHADER_READ_BIT : 0;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(
        commandBuffer,
        writeReady ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &barrier);

    m_descriptors.writeExposure(frame, readView, writeView);

    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = m_targets.exposurePass();
    begin.framebuffer = m_targets.exposureFramebuffer(frame, write);
    begin.renderArea.extent = {3, 1};
    vkCmdBeginRenderPass(commandBuffer, &begin, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport viewport{};
    viewport.width = 3.f;
    viewport.height = 1.f;
    viewport.maxDepth = 1.f;
    VkRect2D scissor{};
    scissor.extent = {3, 1};
    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
    vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    const float flags[4] = {visualStyle() == VisualStyleId::Disney ? 1.f : 0.f, 0.f, 0.f, 0.f};
    vkCmdPushConstants(
        commandBuffer, m_pipelines.exposureLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(flags), flags);
    const VkDescriptorSet sets[] = {
        m_descriptors.hdrSet(frame), m_descriptors.debugSet(frame), m_descriptors.exposureHistSet(frame)};
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        m_pipelines.exposureLayout(),
        0,
        3,
        sets,
        0,
        nullptr);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);
    m_targets.setExposureReady(frame, write, true);
    m_targets.advanceExposure(frame);
}

void VulkanRenderSystem::drawLightingPass(VkCommandBuffer commandBuffer)
{
    const VisualStyleId style = visualStyle();
    VkPipeline ambient = m_pipelines.lighting();
    VkPipeline shade = m_pipelines.lightingAdd();
    VkPipeline wide = m_pipelines.lightingAddWide();
    if (style == VisualStyleId::Disney)
    {
        ambient = m_pipelines.lightingDisney();
        shade = m_pipelines.lightingDisneyAdd();
        wide = m_pipelines.lightingDisneyAddWide();
    }
    else if (style == VisualStyleId::Toon)
    {
        ambient = m_pipelines.lightingToon();
        shade = m_pipelines.lightingToonAdd();
        wide = m_pipelines.lightingToonAddWide();
    }
    else if (style == VisualStyleId::SoftToon)
    {
        ambient = m_pipelines.lightingSoftToon();
        shade = m_pipelines.lightingSoftToonAdd();
        wide = m_pipelines.lightingSoftToonAddWide();
    }
    else if (style == VisualStyleId::Comic || style == VisualStyleId::ComicNoNormal)
    {
        ambient = m_pipelines.lightingComic();
        shade = m_pipelines.lightingComicAdd();
        wide = m_pipelines.lightingComicAddWide();
    }
    else if (visualStyleIsPainted(style))
    {
        ambient = m_pipelines.lightingWatercolor();
        shade = VK_NULL_HANDLE;
        wide = VK_NULL_HANDLE;
    }
    if (!ambient || !m_targets.lightingFramebuffer(m_frameIndex))
    {
        return;
    }

    VkRenderPassBeginInfo lightPass{};
    lightPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    lightPass.renderPass = m_targets.lightingPass();
    lightPass.framebuffer = m_targets.lightingFramebuffer(m_frameIndex);
    lightPass.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(commandBuffer, &lightPass, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);

    const VkDescriptorSet lightSets[] = {m_descriptors.frameSet(m_frameIndex), m_descriptors.debugSet(m_frameIndex)};
    auto bindLighting = [&]() {
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            m_pipelines.lightingLayout(),
            0,
            2,
            lightSets,
            0,
            nullptr);
    };
    auto pushIndex = [&](int index) {
        StencilLightPush push{};
        push.lightIndex = index;
        vkCmdPushConstants(
            commandBuffer,
            m_pipelines.lightingLayout(),
            VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(push),
            &push);
    };

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, ambient);
    bindLighting();
    // -2: the shader adds the ambient term and walks the lights of each pixel's cluster.
    const bool clustered = !visualStyleIsPainted(style) && clusteredLightsEnabled();
    if (!visualStyleIsPainted(style))
    {
        pushIndex(clustered ? kClusteredLightIndex : kStencilLightIndexAmbient);
    }
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    // Watercolor sums every light in one pass too. Its grade is not linear.
    if (visualStyleIsPainted(style) || clustered)
    {
        vkCmdEndRenderPass(commandBuffer);
        return;
    }

    const bool volumes = shade && m_pipelines.lightVolume() && m_pipelines.lightMark() && m_pipelines.lightRestore() &&
                         m_pipelines.volumeLayout();
    static bool stencilFallbackLogged = false;
    if (!volumes && !wide && !stencilFallbackLogged)
    {
        stencilFallbackLogged = true;
        logError("Stencil light pipelines are missing; lights are skipped");
    }

    const int lightCount = static_cast<int>(m_frameUbo.lightCount[0]);
    const Matrix4 lightViewProj = m_projection * m_view;
    const VkExtent2D lightExtent = m_renderExtent;
    VkRect2D fullScissor{};
    fullScissor.extent = lightExtent;
    for (int i = 0; i < lightCount; ++i)
    {
        const LightData& light = m_lights[i];
        if (light.skyOccluder)
        {
            continue;
        }
        const int kind = stencilVolumeKind(static_cast<int>(light.type), light.outerConeDegrees, light.range);
        if (kind < 0)
        {
            continue;
        }
        // A point or spot light only touches the pixels of its volume: scissor its passes to
        // that rectangle instead of shading and restoring the whole screen. A directional
        // light, or a camera inside the volume, keeps the full screen. The rectangle is
        // bottom-up; the lighting viewport is flipped, so the scissor is top-down.
        StencilScreenRect rect;
        const bool scissored = kind != 2 &&
                               stencilLightScreenRect(
                                   light.position,
                                   stencilVolumeBoundingRadius(kind, light.range, light.outerConeDegrees),
                                   lightViewProj,
                                   static_cast<int>(lightExtent.width),
                                   static_cast<int>(lightExtent.height),
                                   rect);
        if (scissored && rect.empty())
        {
            continue;
        }
        VkRect2D lightScissor = fullScissor;
        if (scissored)
        {
            lightScissor.offset.x = rect.x0;
            lightScissor.offset.y = static_cast<int32_t>(lightExtent.height) - rect.y1;
            lightScissor.extent.width = static_cast<uint32_t>(rect.x1 - rect.x0);
            lightScissor.extent.height = static_cast<uint32_t>(rect.y1 - rect.y0);
        }
        vkCmdSetScissor(commandBuffer, 0, 1, &lightScissor);
        if (!volumes)
        {
            if (!wide)
            {
                continue;
            }
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, wide);
            bindLighting();
            pushIndex(i);
            vkCmdDraw(commandBuffer, 3, 1, 0, 0);
            recordPassDraw();
            continue;
        }

        if (kind == 2)
        {
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.lightMark());
            vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        }
        else
        {
            StencilVolumePush volume{};
            const Matrix4 viewProj = m_projection * m_view;
            std::memcpy(volume.viewProj, viewProj.m, sizeof(volume.viewProj));
            volume.centerRange[0] = light.position.x;
            volume.centerRange[1] = light.position.y;
            volume.centerRange[2] = light.position.z;
            volume.centerRange[3] = stencilSphereRadius(light.range);
            volume.directionRadius[0] = light.direction.x;
            volume.directionRadius[1] = light.direction.y;
            volume.directionRadius[2] = light.direction.z;
            volume.directionRadius[3] = kind == 1 ? stencilConeRadius(light.range, light.outerConeDegrees) : 0.f;
            volume.kind[0] = kind == 1 ? 1.f : 0.f;
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.lightVolume());
            vkCmdPushConstants(
                commandBuffer,
                m_pipelines.volumeLayout(),
                VK_SHADER_STAGE_VERTEX_BIT,
                0,
                sizeof(volume),
                &volume);
            const uint32_t verts =
                static_cast<uint32_t>(kind == 1 ? stencilConeVertexCount() : stencilSphereVertexCount());
            vkCmdDraw(commandBuffer, verts, 1, 0, 0);
        }
        recordPassDraw();

        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, shade);
        bindLighting();
        pushIndex(i);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        recordPassDraw();

        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.lightRestore());
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        recordPassDraw();
    }
    vkCmdSetScissor(commandBuffer, 0, 1, &fullScissor);

    vkCmdEndRenderPass(commandBuffer);
}

void VulkanRenderSystem::downsampleHalf(VkCommandBuffer commandBuffer)
{
    if (!commandBuffer || !m_pipelines.depthResolve() || !m_pipelines.halfMinMax() || !m_pipelines.halfScene() ||
        !m_targets.halfReady() || !m_targets.depthResolveFramebuffer(m_frameIndex))
    {
        return;
    }
    const uint32_t halfW = m_targets.halfWidth();
    const uint32_t halfH = m_targets.halfHeight();
    const VkFramebuffer minmaxFb = m_targets.halfMinMaxFramebuffer(m_frameIndex);
    const VkFramebuffer sceneFb = m_targets.halfSceneFramebuffer(m_frameIndex);
    const VkDescriptorSet depthSet = m_descriptors.debugSet(m_frameIndex);
    const VkDescriptorSet hdrSet = m_descriptors.hdrSet(m_frameIndex);
    if (halfW == 0 || halfH == 0 || !minmaxFb || !sceneFb || !depthSet || !hdrSet ||
        !m_targets.depthSampleView(m_frameIndex))
    {
        return;
    }

    auto draw = [&](VkFramebuffer framebuffer, VkPipeline pipeline, VkPipelineLayout layout, VkDescriptorSet set) {
        VkRenderPassBeginInfo pass{};
        pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        pass.renderPass = m_targets.bloomClearPass();
        pass.framebuffer = framebuffer;
        pass.renderArea.extent = {halfW, halfH};
        vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);

        VkViewport viewport{};
        viewport.y = static_cast<float>(halfH);
        viewport.width = static_cast<float>(halfW);
        viewport.height = -static_cast<float>(halfH);
        viewport.maxDepth = 1.f;
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        VkRect2D scissor{};
        scissor.extent = {halfW, halfH};
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(
            commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        recordPassDraw();
        vkCmdEndRenderPass(commandBuffer);
    };

    draw(minmaxFb, m_pipelines.halfMinMax(), m_pipelines.debugLayout(), depthSet);
    draw(sceneFb, m_pipelines.halfScene(), m_pipelines.tonemapLayout(), hdrSet);
}

bool VulkanRenderSystem::drawMotionBlur(VkCommandBuffer commandBuffer)
{
    if (!commandBuffer || !m_pipelines.motionBlur() || !m_pipelines.motionBlurLayout() || !m_targets.blurReady() ||
        !m_targets.halfPass() || !m_targets.motionReady() || !m_pipelines.motion())
    {
        return false;
    }
    const VkImageView velocity = m_targets.motionView(m_frameIndex);
    const VkImageView color = m_targets.blurView(m_frameIndex);
    const VkFramebuffer framebuffer = m_targets.blurFramebuffer(m_frameIndex);
    const VkDescriptorSet hdr = m_descriptors.hdrSet(m_frameIndex);
    if (!velocity || !color || !framebuffer || !hdr)
    {
        return false;
    }
    m_descriptors.writeBlur(m_frameIndex, velocity, color);
    const VkDescriptorSet velocitySet = m_descriptors.blurVelocitySet(m_frameIndex);
    const VkDescriptorSet colorSet = m_descriptors.blurColorSet(m_frameIndex);
    if (!velocitySet || !colorSet)
    {
        return false;
    }

    VkClearValue clear{};
    clear.color = {{0.f, 0.f, 0.f, 1.f}};
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.halfPass();
    pass.framebuffer = framebuffer;
    pass.renderArea.extent = m_renderExtent;
    pass.clearValueCount = 1;
    pass.pClearValues = &clear;
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.motionBlur());
    const VkDescriptorSet sets[] = {hdr, velocitySet};
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        m_pipelines.motionBlurLayout(),
        0,
        2,
        sets,
        0,
        nullptr);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);
    return true;
}

bool VulkanRenderSystem::drawDepthOfField(VkCommandBuffer commandBuffer, bool blurred)
{
    // A perspective camera only: through an orthographic one everything is as far along
    // the view as it looks.
    if (!commandBuffer || !depthOfFieldEnabled() || depthOfField().maxBlur < 0.5f || m_projection.m[11] == 0.f ||
        m_renderExtent.width == 0 || m_renderExtent.height == 0)
    {
        return false;
    }
    auto* hdr = static_cast<VulkanGpuTexture*>(m_targets.hdr(m_frameIndex));
    const VkImageView source = blurred ? m_targets.blurView(m_frameIndex) : (hdr ? hdr->view() : VK_NULL_HANDLE);
    const VkImageView depth = m_targets.depthSampleView(m_frameIndex);
    const VkImageView color = m_targets.dofView(m_frameIndex);
    const VkFramebuffer framebuffer = m_targets.dofFramebuffer(m_frameIndex);
    if (!m_pipelines.depthOfField() || !m_pipelines.depthOfFieldLayout() || !m_targets.halfPass() || !source ||
        !depth || !color || !framebuffer)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Depth of field is missing; the picture stays sharp");
        }
        return false;
    }
    m_descriptors.writeDof(m_frameIndex, source, depth, color);
    const VkDescriptorSet sourceSet = m_descriptors.dofSourceSet(m_frameIndex);
    const VkDescriptorSet depthSet = m_descriptors.dofDepthSet(m_frameIndex);
    if (!sourceSet || !depthSet || !m_descriptors.dofColorSet(m_frameIndex))
    {
        return false;
    }

    struct FocusPush
    {
        float focus[4];
        float invResolution[4];
        // x: DepthOfFieldSettings::nearBlurRange.
        float lens[4];
    };
    static_assert(sizeof(FocusPush) == VulkanPipelines::kDepthOfFieldPushSize, "depth_of_field.frag push block");
    FocusPush push{};
    // The third row of a view matrix is the camera's backward axis in world space.
    vector3 forward{-m_view.m[2], -m_view.m[6], -m_view.m[10]};
    if (forward.lengthSquared() > 0.f)
    {
        forward = forward.normalized();
    }
    Matrix4 invViewProj;
    std::memcpy(invViewProj.m, m_frameUbo.invViewProj, sizeof(invViewProj.m));
    const DepthToDistance metres = depthToDistance(invViewProj, m_cameraPos, forward, true);
    push.invResolution[2] = metres.scale;
    push.invResolution[3] = metres.offset;
    const DepthOfFieldSettings& lens = depthOfField();
    push.focus[0] = lens.focusDistance;
    push.focus[1] = lens.focusRange;
    push.focus[2] = lens.blurRange;
    // The widest blur is given for a picture 1080 lines high.
    push.focus[3] = lens.maxBlur * static_cast<float>(m_renderExtent.height) / 1080.f;
    push.lens[0] = lens.nearBlurRange;
    push.invResolution[0] = 1.f / static_cast<float>(m_renderExtent.width);
    push.invResolution[1] = 1.f / static_cast<float>(m_renderExtent.height);

    VkClearValue clear{};
    clear.color = {{0.f, 0.f, 0.f, 1.f}};
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.halfPass();
    pass.framebuffer = framebuffer;
    pass.renderArea.extent = m_renderExtent;
    pass.clearValueCount = 1;
    pass.pClearValues = &clear;
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.depthOfField());
    const VkDescriptorSet sets[] = {sourceSet, depthSet};
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        m_pipelines.depthOfFieldLayout(),
        0,
        2,
        sets,
        0,
        nullptr);
    vkCmdPushConstants(
        commandBuffer,
        m_pipelines.depthOfFieldLayout(),
        VK_SHADER_STAGE_FRAGMENT_BIT,
        0,
        sizeof(push),
        &push);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);
    return true;
}

void VulkanRenderSystem::noteScreenOcclusion(int aoMode, bool cavity, bool contact)
{
    m_screenAoMode = aoMode;
    m_screenCavity = cavity;
    m_screenContact = contact;
}

bool VulkanRenderSystem::ensureScreenOcclusionDefaults()
{
    if (m_occlusionWhite && m_bentBlack)
    {
        return true;
    }
    if (!m_textureFactory)
    {
        return false;
    }
    if (!m_occlusionWhite)
    {
        m_occlusionWhite.reset(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
        const std::uint8_t white = 255;
        if (!m_occlusionWhite ||
            !m_occlusionWhite->allocate(1, 1, GpuTextureFormat::R8Unorm, &white, GpuSamplerMode::ClampNearest))
        {
            m_occlusionWhite.reset();
            return false;
        }
    }
    if (!m_bentBlack)
    {
        m_bentBlack.reset(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
        const std::uint8_t black[4] = {0, 0, 0, 0};
        if (!m_bentBlack ||
            !m_bentBlack->allocate(1, 1, GpuTextureFormat::RGBA8Unorm, black, GpuSamplerMode::ClampNearest))
        {
            m_bentBlack.reset();
            return false;
        }
    }
    return m_occlusionWhite && m_bentBlack;
}

// Decides what the occlusion and contact passes draw this frame and points the lighting set
// at their results. It runs before any pass is recorded: that set is bound from the decals
// on, and updating a set after a command buffer has bound it invalidates the command buffer.
void VulkanRenderSystem::prepareScreenOcclusion()
{
    m_occlusionPlan = {};
    const bool defaults = ensureScreenOcclusionDefaults();
    auto viewOf = [](GpuTexture* texture) -> VkImageView {
        auto* image = static_cast<VulkanGpuTexture*>(texture);
        return image ? image->view() : VK_NULL_HANDLE;
    };
    const VkImageView whiteView = viewOf(m_occlusionWhite.get());
    const VkImageView blackView = viewOf(m_bentBlack.get());
    const bool maskReady = m_pipelines.shadowMask() && m_targets.shadowMaskFramebuffer(m_frameIndex) &&
                           m_targets.shadowMaskView(m_frameIndex);
    const bool drawContact = m_screenContact && m_frameUbo.lightCount[2] >= 0.f && maskReady &&
                             m_pipelines.contactShadow() && m_targets.contactMaskFramebuffer(m_frameIndex) &&
                             m_targets.contactMaskView(m_frameIndex);
    const bool wantOcclusion = m_screenAoMode != 0 || m_screenCavity || !defaults;
    const bool drawOcclusion = wantOcclusion && m_pipelines.screenOcclusion() &&
                               m_targets.screenOcclusionPass() && m_targets.occlusionFramebuffer(m_frameIndex) &&
                               m_targets.occlusionView(m_frameIndex) && m_targets.bentNormalView(m_frameIndex);
    if (!m_screenOcclusionLogged)
    {
        if (m_screenContact && maskReady && !m_pipelines.contactShadow())
        {
            m_screenOcclusionLogged = true;
            logError("Contact shadow pipeline is missing; the sun mask stays as the cascades wrote it");
        }
        if (wantOcclusion && !m_pipelines.screenOcclusion())
        {
            m_screenOcclusionLogged = true;
            logError("Screen occlusion pipeline is missing; ambient stays undarkened");
        }
    }

    VkImageView occlusionView = drawOcclusion ? m_targets.occlusionView(m_frameIndex) : whiteView;
    VkImageView bentView = drawOcclusion ? m_targets.bentNormalView(m_frameIndex) : blackView;
    if (!occlusionView)
    {
        occlusionView = m_targets.occlusionView(m_frameIndex);
    }
    if (!bentView)
    {
        bentView = m_targets.bentNormalView(m_frameIndex);
    }
    const VkImageView lightingMask =
        drawContact ? m_targets.contactMaskView(m_frameIndex) : m_targets.shadowMaskView(m_frameIndex);
    m_descriptors.writeScreenOcclusion(
        m_frameIndex, occlusionView, bentView, lightingMask, m_targets.shadowMaskView(m_frameIndex));
    m_occlusionPlan.drawContact = drawContact;
    m_occlusionPlan.drawOcclusion = drawOcclusion;
}

void VulkanRenderSystem::recordScreenOcclusion(VkCommandBuffer commandBuffer)
{
    if (!commandBuffer)
    {
        return;
    }
    const bool drawContact = m_occlusionPlan.drawContact;
    const bool drawOcclusion = m_occlusionPlan.drawOcclusion;

    const VkDescriptorSet sets[] = {m_descriptors.frameSet(m_frameIndex), m_descriptors.debugSet(m_frameIndex)};
    if (!sets[0] || !sets[1])
    {
        return;
    }
    if (drawContact)
    {
        VkRenderPassBeginInfo pass{};
        pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        pass.renderPass = m_targets.shadowMaskPass();
        pass.framebuffer = m_targets.contactMaskFramebuffer(m_frameIndex);
        pass.renderArea.extent = m_renderExtent;
        vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
        setRenderViewport(commandBuffer);
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.contactShadow());
        vkCmdBindDescriptorSets(
            commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.lightingLayout(), 0, 2, sets, 0, nullptr);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        recordPassDraw();
        vkCmdEndRenderPass(commandBuffer);
    }
    if (drawOcclusion)
    {
        VkRenderPassBeginInfo pass{};
        pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        pass.renderPass = m_targets.screenOcclusionPass();
        pass.framebuffer = m_targets.occlusionFramebuffer(m_frameIndex);
        pass.renderArea.extent = m_renderExtent;
        vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
        setRenderViewport(commandBuffer);
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.screenOcclusion());
        vkCmdBindDescriptorSets(
            commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.lightingLayout(), 0, 2, sets, 0, nullptr);
        const int push[4] = {m_screenAoMode, m_screenCavity ? 1 : 0, 0, 0};
        vkCmdPushConstants(
            commandBuffer,
            m_pipelines.lightingLayout(),
            VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(push),
            push);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        recordPassDraw();
        vkCmdEndRenderPass(commandBuffer);
    }
}

void VulkanRenderSystem::executePass(FramePassId pass)
{
    Frame& frame = m_frames[m_frameIndex];
    switch (pass)
    {
    case FramePassId::Geometry:
        break;
    case FramePassId::Shadows:
        drawShadowPass();
        break;
    case FramePassId::Lighting:
    {
        resolveDepthForLighting(frame.commandBuffer);
        if (m_pipelines.shadowMask() && m_targets.shadowMaskFramebuffer(m_frameIndex))
        {
            VkRenderPassBeginInfo maskPass{};
            maskPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            maskPass.renderPass = m_targets.shadowMaskPass();
            maskPass.framebuffer = m_targets.shadowMaskFramebuffer(m_frameIndex);
            maskPass.renderArea.extent = m_renderExtent;
            vkCmdBeginRenderPass(frame.commandBuffer, &maskPass, VK_SUBPASS_CONTENTS_INLINE);
            setRenderViewport(frame.commandBuffer);
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.shadowMask());
            const VkDescriptorSet maskSets[] = {
                m_descriptors.frameSet(m_frameIndex),
                m_descriptors.debugSet(m_frameIndex)};
            vkCmdBindDescriptorSets(
                frame.commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.lightingLayout(),
                0,
                2,
                maskSets,
                0,
                nullptr);
            vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
            recordPassDraw();
            vkCmdEndRenderPass(frame.commandBuffer);
        }
        recordScreenOcclusion(frame.commandBuffer);
        drawLightingPass(frame.commandBuffer);
        drawExposureMeter(frame.commandBuffer);
        if (visualStyle() == VisualStyleId::Disney)
        {
            drawSkinScatter(frame.commandBuffer);
            drawIndirect(frame.commandBuffer);
            drawScreenReflection(frame.commandBuffer);
        }
        // After everything that lights the opaque surfaces.
        drawDistanceFog(frame.commandBuffer);
        // The shafts hide behind that fog by themselves (light_shafts.glsl).
        drawLightShafts(frame.commandBuffer);
        break;
    }
    case FramePassId::Transparent:
        drawTransparentPass();
        break;
    case FramePassId::Bloom:
        drawBloomPass();
        break;
    case FramePassId::Tonemap:
    case FramePassId::DebugGBuffer:
    {
        bool blurred = false;
        if (pass == FramePassId::Tonemap)
        {
            downsampleHalf(frame.commandBuffer);
            blurred = drawMotionBlur(frame.commandBuffer);
            if (!blurred && m_targets.motionReady() && m_pipelines.motion())
            {
                static bool logged = false;
                if (!logged)
                {
                    logged = true;
                    logError("Motion blur is missing; moving meshes stay sharp");
                }
            }
        }
        // Off: the tonemap writes the picture itself, the same way as when SMAA cannot run.
        const bool aaOff = antiAliasing() == AntiAliasing::Off;
        if (aaOff && pass == FramePassId::Tonemap)
        {
            // The frames kept from before are not the ones before the next anti-aliased frame.
            for (TemporalHistory& history : m_temporal)
            {
                history.valid = false;
            }
        }
        const bool wantAa = !aaOff && pass == FramePassId::Tonemap && m_pipelines.tonemapAa() && m_pipelines.smaa() &&
                            m_targets.aaFramebuffer(m_frameIndex) && m_targets.aaView(m_frameIndex);
        // Temporal anti-aliasing was decided in setViewProjection, with the jitter. Here it
        // gets its history, or gives up for good: a frame drawn with the jitter and resolved
        // by SMAA shakes, so that may happen once.
        const bool jittered = m_taaJitterNdc[0] != 0.f || m_taaJitterNdc[1] != 0.f;
        const int taaWrite = m_taaWrite == 0 ? 0 : 1;
        bool taaPlanned = false;
        if (wantAa && taaActive())
        {
            const VkExtent2D extent = m_swapchain.extent();
            taaPlanned = m_textureFactory && m_targets.depthSampleView(m_frameIndex) &&
                         m_targets.ensureTaaHistory(m_device, *m_textureFactory, extent.width, extent.height) &&
                         m_targets.taaFramebuffer(taaWrite) && m_targets.taaView(0) && m_targets.taaView(1);
            if (!taaPlanned)
            {
                m_taaBroken = true;
                logError("Temporal anti-aliasing is missing; the frame stays on SMAA");
            }
        }
        bool aa = false;
        if (wantAa)
        {
            // The set SMAA reads the tonemapped frame through. Under temporal anti-aliasing
            // SMAA does not run, and the present pass reads the new history through it.
            m_descriptors.writeAa(
                m_frameIndex, taaPlanned ? m_targets.taaView(taaWrite) : m_targets.aaView(m_frameIndex));
            aa = m_descriptors.aaSet(m_frameIndex) != VK_NULL_HANDLE;
        }
        // The scene's own table, over the engine's, crossed to its second one in binding 1
        // (Render/SceneGrade.h). With only a second table the neutral strip is the first.
        // With none, white: the shader then has something bound and its strength is 0.
        const SceneGradeBind sceneGradeTables = sceneGradeBind(*this);
        Texture* sceneLut = sceneGradeTables.lut ? sceneGradeTables.lut : m_neutralGradeLut.get();
        float sceneGrade = sceneLut && sceneLut->gpu() ? sceneGradeTables.strength : 0.f;
        float sceneBlend = sceneGradeTables.blend;
        Texture* sceneBlendLut = sceneGradeTables.blendLut ? sceneGradeTables.blendLut : m_white.get();
        VkDescriptorSet sceneGradeSet = sceneGrade > 0.f
            ? m_descriptors.materialSet(sceneLut, sceneBlendLut, scalarTexture(0.f), scalarTexture(1.f))
            : VK_NULL_HANDLE;
        if (!sceneGradeSet)
        {
            sceneGrade = 0.f;
            sceneBlend = 0.f;
            sceneGradeSet =
                m_descriptors.materialSet(m_white.get(), m_white.get(), scalarTexture(0.f), scalarTexture(1.f));
        }
        // The picture the tonemap reads: the depth of field's when it ran, else the
        // motion blur's, else the lit one.
        const bool focused = pass == FramePassId::Tonemap && drawDepthOfField(frame.commandBuffer, blurred);
        const VkDescriptorSet tonemapSets[] = {
            focused ? m_descriptors.dofColorSet(m_frameIndex)
                    : (blurred ? m_descriptors.blurColorSet(m_frameIndex) : m_descriptors.hdrSet(m_frameIndex)),
            m_descriptors.exposureSet(m_frameIndex),
            m_descriptors.gradeSet(),
            sceneGradeSet};
        // tonemap.frag's GradeFlags: flags, then more (x: the scene grade's blend).
        const float gradeFlags[8] = {
            m_gradeLut ? 1.f : 0.f,
            sceneGrade,
            vignette(),
            watercolorSheet(visualStyle() == VisualStyleId::WatercolorComic, watercolor(), time()),
            sceneBlend,
            0.f,
            0.f,
            0.f};
        if (aa)
        {
            VkRenderPassBeginInfo aaPass{};
            aaPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            aaPass.renderPass = m_targets.aaPass();
            aaPass.framebuffer = m_targets.aaFramebuffer(m_frameIndex);
            aaPass.renderArea.extent = m_renderExtent;
            vkCmdBeginRenderPass(frame.commandBuffer, &aaPass, VK_SUBPASS_CONTENTS_INLINE);
            setRenderViewport(frame.commandBuffer);
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.tonemapAa());
            vkCmdBindDescriptorSets(
                frame.commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.tonemapDrawLayout(),
                0,
                4,
                tonemapSets,
                0,
                nullptr);
            vkCmdPushConstants(
                frame.commandBuffer,
                m_pipelines.tonemapDrawLayout(),
                VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(gradeFlags),
                gradeFlags);
            vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
            recordPassDraw();
            vkCmdEndRenderPass(frame.commandBuffer);
        }
        bool temporal = false;
        int temporalWrite = 0;
        bool velocityReady = false;
        bool taa = false;
        if (aa && taaPlanned)
        {
            taa = drawTaaResolve(frame.commandBuffer, taaWrite);
            if (!taa)
            {
                // Back to SMAA, which reads the tonemapped frame through this set.
                m_taaBroken = true;
                logError("Temporal anti-aliasing is missing; the frame stays on SMAA");
                m_descriptors.writeAa(m_frameIndex, m_targets.aaView(m_frameIndex));
            }
        }
        if (pass == FramePassId::Tonemap && taa != m_taaDrewLast && !m_hiddenFrame)
        {
            // The other resolve's history is a frame of a different kind.
            m_taaDrewLast = taa;
            if (!taa)
            {
                m_taaValid = false;
            }
            for (TemporalHistory& history : m_temporal)
            {
                history.valid = false;
            }
        }
        if (jittered && !taa)
        {
            m_temporal[m_frameIndex].valid = false;
        }
        if (aa && !taa && m_pipelines.smaaTarget() && m_pipelines.temporal() && m_targets.temporalReady())
        {
            TemporalHistory& history = m_temporal[m_frameIndex];
            temporalWrite = history.write == 0 ? 0 : 1;
            const VkFramebuffer historyFb = m_targets.temporalFramebuffer(m_frameIndex, temporalWrite);
            const VkImageView currentView = m_targets.temporalView(m_frameIndex, temporalWrite);
            const VkImageView depthView = m_targets.depthSampleView(m_frameIndex);
            if (historyFb && currentView && depthView)
            {
                VkRenderPassBeginInfo historyPass{};
                historyPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
                historyPass.renderPass = m_targets.aaPass();
                historyPass.framebuffer = historyFb;
                historyPass.renderArea.extent = m_renderExtent;
                vkCmdBeginRenderPass(frame.commandBuffer, &historyPass, VK_SUBPASS_CONTENTS_INLINE);
                setRenderViewport(frame.commandBuffer);
                vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.smaaTarget());
                const VkDescriptorSet edgeSet = m_descriptors.aaSet(m_frameIndex);
                vkCmdBindDescriptorSets(
                    frame.commandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    m_pipelines.tonemapLayout(),
                    0,
                    1,
                    &edgeSet,
                    0,
                    nullptr);
                vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
                recordPassDraw();
                vkCmdEndRenderPass(frame.commandBuffer);

                const VkImageView historyView =
                    history.valid ? m_targets.temporalView(m_frameIndex, 1 - temporalWrite) : currentView;
                const VkImageView motionView = m_targets.motionView(m_frameIndex);
                velocityReady = motionView != VK_NULL_HANDLE && m_pipelines.motion() != VK_NULL_HANDLE;
                const VkImageView velocityView = velocityReady ? motionView : currentView;
                if (historyView)
                {
                    m_descriptors.writeTemporal(m_frameIndex, currentView, historyView, depthView, velocityView);
                    temporal = m_descriptors.temporalCurrentSet(m_frameIndex) &&
                               m_descriptors.temporalHistorySet(m_frameIndex) &&
                               m_descriptors.temporalDepthSet(m_frameIndex) &&
                               m_descriptors.temporalVelocitySet(m_frameIndex);
                }
            }
        }
        if (aa && !taa && !temporal)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Temporal resolve is missing; the frame stays spatial");
            }
        }
        else if (temporal && !velocityReady)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Motion vectors are missing; moving edges stay on the current frame");
            }
        }
        VkClearValue presentClears[2]{};
        presentClears[0].color = {{0.12f, 0.12f, 0.14f, 1.f}};
        presentClears[1].depthStencil = {1.f, 0};
        VkRenderPassBeginInfo presentPass{};
        presentPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        presentPass.renderPass = m_swapchain.renderPass();
        presentPass.framebuffer = m_swapchain.framebuffer(m_imageIndex);
        presentPass.renderArea.extent = m_swapchain.extent();
        presentPass.clearValueCount = 2;
        presentPass.pClearValues = presentClears;
        vkCmdBeginRenderPass(frame.commandBuffer, &presentPass, VK_SUBPASS_CONTENTS_INLINE);
        setSwapchainViewport(frame.commandBuffer);
        if (pass == FramePassId::DebugGBuffer)
        {
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.debug());
            const VkDescriptorSet debugSet = m_descriptors.debugSet(m_frameIndex);
            vkCmdBindDescriptorSets(
                frame.commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.debugLayout(),
                0,
                1,
                &debugSet,
                0,
                nullptr);
        }
        else if (taa)
        {
            // The new history, sharpened. UI draws next, on the swapchain, and never enters it.
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.taaPresent());
            const VkDescriptorSet historySet = m_descriptors.aaSet(m_frameIndex);
            vkCmdBindDescriptorSets(
                frame.commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.tonemapLayout(),
                0,
                1,
                &historySet,
                0,
                nullptr);
        }
        else if (temporal)
        {
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.temporal());
            const VkDescriptorSet resolveSets[] = {
                m_descriptors.temporalCurrentSet(m_frameIndex),
                m_descriptors.temporalHistorySet(m_frameIndex),
                m_descriptors.temporalDepthSet(m_frameIndex),
                m_descriptors.temporalVelocitySet(m_frameIndex)};
            vkCmdBindDescriptorSets(
                frame.commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.temporalLayout(),
                0,
                4,
                resolveSets,
                0,
                nullptr);
            TemporalPush push{};
            std::memcpy(push.invViewProj, m_invViewProjPlain.m, sizeof(push.invViewProj));
            const Matrix4 prev = m_temporal[m_frameIndex].valid ? m_temporal[m_frameIndex].prevViewProj
                                                                : Matrix4::identity();
            std::memcpy(push.prevViewProj, prev.m, sizeof(push.prevViewProj));
            push.flags[0] = m_temporal[m_frameIndex].valid ? 1.f : 0.f;
            push.flags[1] = velocityReady ? 1.f : 0.f;
            vkCmdPushConstants(
                frame.commandBuffer,
                m_pipelines.temporalLayout(),
                VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(push),
                &push);
        }
        else if (aa)
        {
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.smaa());
            const VkDescriptorSet edgeSet = m_descriptors.aaSet(m_frameIndex);
            vkCmdBindDescriptorSets(
                frame.commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.tonemapLayout(),
                0,
                1,
                &edgeSet,
                0,
                nullptr);
        }
        else
        {
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.tonemap());
            vkCmdBindDescriptorSets(
                frame.commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.tonemapDrawLayout(),
                0,
                4,
                tonemapSets,
                0,
                nullptr);
            vkCmdPushConstants(
                frame.commandBuffer,
                m_pipelines.tonemapDrawLayout(),
                VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(gradeFlags),
                gradeFlags);
        }
        vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
        recordPassDraw();
        if (temporal)
        {
            TemporalHistory& history = m_temporal[m_frameIndex];
            history.prevViewProj = m_viewProjPlain;
            history.valid = true;
            history.write = 1 - temporalWrite;
        }
        if (taa)
        {
            m_taaPrevViewProj = m_viewProjPlain;
            m_taaValid = true;
            m_taaWrite = 1 - taaWrite;
        }
        if (pass == FramePassId::Tonemap && m_outlineMasked && m_pipelines.outlineRing())
        {
            const VkImageView maskView = m_targets.outlineView(m_frameIndex);
            m_descriptors.writeOutline(m_frameIndex, maskView);
            const VkDescriptorSet maskSet = m_descriptors.outlineSet(m_frameIndex);
            if (maskView && maskSet)
            {
                vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.outlineRing());
                vkCmdBindDescriptorSets(
                    frame.commandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    m_pipelines.tonemapLayout(),
                    0,
                    1,
                    &maskSet,
                    0,
                    nullptr);
                vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
                recordPassDraw();
            }
        }
        m_outlineMasked = false;
        // UI stays in this pass, after the resolve, and is not filtered.
        drawUiPass(frame.commandBuffer);
        vkCmdEndRenderPass(frame.commandBuffer);
        m_swapchainColorReady = true;
        break;
    }
    case FramePassId::DebugOverdraw:
    {
        drawOverdraw(frame.commandBuffer);
        VkClearValue presentClears[2]{};
        presentClears[0].color = {{0.02f, 0.02f, 0.03f, 1.f}};
        presentClears[1].depthStencil = {1.f, 0};
        VkRenderPassBeginInfo presentPass{};
        presentPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        presentPass.renderPass = m_swapchain.renderPass();
        presentPass.framebuffer = m_swapchain.framebuffer(m_imageIndex);
        presentPass.renderArea.extent = m_swapchain.extent();
        presentPass.clearValueCount = 2;
        presentPass.pClearValues = presentClears;
        vkCmdBeginRenderPass(frame.commandBuffer, &presentPass, VK_SUBPASS_CONTENTS_INLINE);
        setSwapchainViewport(frame.commandBuffer);
        const VkDescriptorSet overdrawSet = m_descriptors.overdrawSet(m_frameIndex);
        if (m_pipelines.overdrawView() && overdrawSet)
        {
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.overdrawView());
            vkCmdBindDescriptorSets(
                frame.commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.tonemapLayout(),
                0,
                1,
                &overdrawSet,
                0,
                nullptr);
            vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
            recordPassDraw();
        }
        drawUiPass(frame.commandBuffer);
        vkCmdEndRenderPass(frame.commandBuffer);
        m_swapchainColorReady = true;
        break;
    }
    }
}

void VulkanRenderSystem::drawOverdraw(VkCommandBuffer commandBuffer)
{
    const VkPipeline gequal = m_pipelines.overdrawGequal();
    const VkPipeline equal = m_pipelines.overdrawEqual();
    const VkFramebuffer framebuffer = m_targets.overdrawFramebuffer(m_frameIndex);
    if (!commandBuffer || !gequal || !equal || !framebuffer || !m_pipelines.overdrawLayout())
    {
        return;
    }

    VkClearValue clears[2]{};
    clears[0].color = {{0.f, 0.f, 0.f, 0.f}};
    clears[1].depthStencil = {sceneClearDepth(drawToFarPlane()), 0};
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.overdrawPass();
    pass.framebuffer = framebuffer;
    pass.renderArea.extent = m_renderExtent;
    pass.clearValueCount = 2;
    pass.pClearValues = clears;
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);

    for (const OpaqueDraw& draw : m_overdrawDraws)
    {
        if (draw.bucket == OpaqueBucket::Prepassed)
        {
            if (drawOverdrawCommand(commandBuffer, draw, gequal))
            {
                recordIndexedDraw(m_frameStats.drawsOpaque, draw.indexCount);
            }
        }
    }
    for (const OpaqueDraw& draw : m_overdrawDraws)
    {
        const VkPipeline pipeline = draw.bucket == OpaqueBucket::Prepassed ? equal : gequal;
        if (drawOverdrawCommand(commandBuffer, draw, pipeline))
        {
            recordIndexedDraw(m_frameStats.drawsOpaque, draw.indexCount);
        }
    }
    vkCmdEndRenderPass(commandBuffer);
}

bool VulkanRenderSystem::drawOverdrawCommand(
    VkCommandBuffer commandBuffer,
    const OpaqueDraw& draw,
    VkPipeline pipeline)
{
    if (!pipeline || !draw.mesh || !m_meshes || draw.indexCount == 0)
    {
        return false;
    }
    const VulkanGpuMesh* gpu = m_meshes->get(*draw.mesh);
    const VkDescriptorSet skin = m_descriptors.skinSet(m_frameIndex);
    if (!gpu || !gpu->valid() || !skin)
    {
        return false;
    }

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdPushConstants(
        commandBuffer,
        m_pipelines.overdrawLayout(),
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        0,
        sizeof(GeometryPushConstants),
        &draw.push);
    const uint32_t skinOffset = draw.terrain ? 0u : draw.skinOffset;
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        m_pipelines.overdrawLayout(),
        0,
        1,
        &skin,
        1,
        &skinOffset);
    const VkBuffer vertexBuffers[] = {gpu->vertexBuffer(), gpu->skinBuffer()};
    const VkDeviceSize vertexOffsets[] = {0, 0};
    vkCmdBindVertexBuffers(commandBuffer, 0, 2, vertexBuffers, vertexOffsets);
    vkCmdBindIndexBuffer(commandBuffer, gpu->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(commandBuffer, draw.indexCount, 1, draw.indexOffset, 0, 0);
    return true;
}

bool VulkanRenderSystem::drawOpaqueCommand(
    VkCommandBuffer commandBuffer,
    const OpaqueDraw& draw,
    VkPipeline pipeline,
    std::uint32_t skinOffset,
    OpaqueBindState& state,
    const OpaqueBatch& batch)
{
    if (!pipeline || !draw.mesh || !m_meshes || !draw.textures)
    {
        return false;
    }
    const VulkanGpuMesh* gpu = m_meshes->get(*draw.mesh);
    if (!gpu || !gpu->valid())
    {
        return false;
    }

    if (pipeline != state.pipeline)
    {
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        state.pipeline = pipeline;
    }
    if (batch.count > 1)
    {
        // The instance buffer carries each world matrix (see instance.inc.glsl).
        GeometryPushConstants push = draw.push;
        push.mvp = m_projection * m_view;
        push.model = Matrix4::identity();
        vkCmdPushConstants(
            commandBuffer,
            m_pipelines.geometryLayout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GeometryPushConstants),
            &push);
    }
    else
    {
        vkCmdPushConstants(
            commandBuffer,
            m_pipelines.geometryLayout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GeometryPushConstants),
            &draw.push);
    }
    if (!state.instancesBound)
    {
        // Binding 2 is part of every geometry pipeline, so single draws bind it too.
        const VkBuffer instances = instanceBuffer();
        if (!instances)
        {
            return false;
        }
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commandBuffer, 2, 1, &instances, &offset);
        state.instancesBound = true;
    }

    // Set 0 is the frame, 1 the material textures, 2 the skin palette (dynamic offset).
    if (!state.frameSetBound || draw.textures != state.textures)
    {
        const VkDescriptorSet sets[] = {
            m_descriptors.frameSet(m_frameIndex), draw.textures, m_descriptors.skinSet(m_frameIndex)};
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            m_pipelines.geometryLayout(),
            0,
            3,
            sets,
            1,
            &skinOffset);
        state.frameSetBound = true;
        state.textures = draw.textures;
        state.skinOffset = skinOffset;
    }
    else if (skinOffset != state.skinOffset)
    {
        const VkDescriptorSet skinSet = m_descriptors.skinSet(m_frameIndex);
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            m_pipelines.geometryLayout(),
            2,
            1,
            &skinSet,
            1,
            &skinOffset);
        state.skinOffset = skinOffset;
    }

    const VkBuffer vertexBuffer = gpu->vertexBuffer();
    const VkBuffer skinBuffer = gpu->skinBuffer();
    if (vertexBuffer != state.vertex || skinBuffer != state.skin)
    {
        const VkBuffer vertexBuffers[] = {vertexBuffer, skinBuffer};
        const VkDeviceSize vertexOffsets[] = {0, 0};
        vkCmdBindVertexBuffers(commandBuffer, 0, 2, vertexBuffers, vertexOffsets);
        state.vertex = vertexBuffer;
        state.skin = skinBuffer;
    }
    const VkBuffer indexBuffer = gpu->indexBuffer();
    if (indexBuffer != state.index)
    {
        vkCmdBindIndexBuffer(commandBuffer, indexBuffer, 0, VK_INDEX_TYPE_UINT32);
        state.index = indexBuffer;
    }
    vkCmdDrawIndexed(commandBuffer, draw.indexCount, batch.count, draw.indexOffset, 0, batch.firstInstance);
    return true;
}

VkBuffer VulkanRenderSystem::instanceBuffer() const
{
    const Frame& frame = m_frames[m_frameIndex];
    return frame.instances ? static_cast<const VulkanGpuBuffer&>(*frame.instances).buffer() : VK_NULL_HANDLE;
}

// Temporal anti-aliasing: the tonemapped frame in the AA target and the history of the
// frames before it become the next history (taa_resolve.glsl). The present pass then
// sharpens that onto the swapchain.
bool VulkanRenderSystem::drawTaaResolve(VkCommandBuffer commandBuffer, int write)
{
    const VkImageView currentView = m_targets.aaView(m_frameIndex);
    const VkImageView depthView = m_targets.depthSampleView(m_frameIndex);
    const VkImageView motionView = m_targets.motionView(m_frameIndex);
    const bool velocityReady = motionView != VK_NULL_HANDLE && m_pipelines.motion() != VK_NULL_HANDLE;
    // Without a history the current frame stands in: the shader does not read it then.
    const VkImageView historyView = m_taaValid ? m_targets.taaView(1 - write) : currentView;
    const VkFramebuffer target = m_targets.taaFramebuffer(write);
    if (!commandBuffer || !currentView || !depthView || !historyView || !target)
    {
        return false;
    }
    m_descriptors.writeTemporal(
        m_frameIndex, currentView, historyView, depthView, velocityReady ? motionView : currentView, true);
    const VkDescriptorSet sets[] = {
        m_descriptors.temporalCurrentSet(m_frameIndex),
        m_descriptors.temporalHistorySet(m_frameIndex),
        m_descriptors.temporalDepthSet(m_frameIndex),
        m_descriptors.temporalVelocitySet(m_frameIndex)};
    if (!sets[0] || !sets[1] || !sets[2] || !sets[3])
    {
        return false;
    }

    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.bloomClearPass();
    pass.framebuffer = target;
    pass.renderArea.extent = m_swapchain.extent();
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setSwapchainViewport(commandBuffer);
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.taaResolve());
    vkCmdBindDescriptorSets(
        commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.temporalLayout(), 0, 4, sets, 0, nullptr);
    // No jitter in either matrix: a still camera then reads each history texel in place.
    TemporalPush push{};
    std::memcpy(push.invViewProj, m_invViewProjPlain.m, sizeof(push.invViewProj));
    const Matrix4 prev = m_taaValid ? m_taaPrevViewProj : m_viewProjPlain;
    std::memcpy(push.prevViewProj, prev.m, sizeof(push.prevViewProj));
    // 2: the camera has not moved since the history was written. The resolve then reads
    // every pixel that has no motion of its own exactly in place.
    const bool cameraStill =
        m_taaValid && std::memcmp(m_taaPrevViewProj.m, m_viewProjPlain.m, sizeof(m_viewProjPlain.m)) == 0;
    push.flags[0] = m_taaValid ? (cameraStill ? 2.f : 1.f) : 0.f;
    push.flags[1] = velocityReady ? 1.f : 0.f;
    // The jitter as a shift of uv, for the resolve under a render scale. uv y runs down
    // here, against normalised device space.
    push.flags[2] = 0.5f * m_taaJitterNdc[0];
    push.flags[3] = -0.5f * m_taaJitterNdc[1];
    vkCmdPushConstants(
        commandBuffer, m_pipelines.temporalLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    recordPassDraw();
    vkCmdEndRenderPass(commandBuffer);
    return true;
}

void VulkanRenderSystem::collectMotion()
{
    m_motionDraws.clear();
    m_shutterDraws.clear();
    m_hullMotion.clear();
    m_hullShutter.clear();
    m_motionDrawn = false;
    auto& worlds = m_motionWorld[m_frameIndex];
    auto& slotPoses = m_motionPoses[m_frameIndex];
    // Red and green are against the history the resolve of this frame reads. The
    // one-frame resolve keeps one per in-flight slot, so that is this slot's last frame.
    // Temporal anti-aliasing keeps one for all, so it is the last frame presented. A mesh
    // is drawn when its world matrix or its pose changed since that frame: its previous
    // position is its bind vertex under the palette and the world it had then, so a limb
    // that moves while the node stands still has its own motion. Everything else is
    // placed by the camera.
    const bool taa = taaActive();
    const bool history = taa ? m_presentedValid : m_temporal[m_frameIndex].valid;
    const Matrix4 prevView = taa ? m_presentedViewProj : m_temporal[m_frameIndex].prevViewProj;
    const auto& prevWorlds = taa ? m_presentedWorld : worlds;
    const MotionPoses& prevPoses = taa ? m_presentedPoses : slotPoses;
    const Matrix4 presentedView = m_presentedViewProj;
    // The previous palette of a pose, uploaded once per instance and history.
    std::unordered_map<MotionKey, std::uint32_t, MotionKeyHash> historyOffsets;
    std::unordered_map<MotionKey, std::uint32_t, MotionKeyHash> presentedOffsets;
    const auto prevSkin = [&](std::unordered_map<MotionKey, std::uint32_t, MotionKeyHash>& offsets,
                              const MotionKey& key,
                              const Matrix4* prevPose,
                              std::uint32_t count,
                              std::uint32_t current) {
        if (!prevPose)
        {
            return current;
        }
        const auto uploaded = offsets.find(key);
        const std::uint32_t offset =
            uploaded != offsets.end() ? uploaded->second : (offsets[key] = uploadSkin(prevPose, count));
        // A full ring keeps the current pose: no motion of its own.
        return offset != 0 ? offset : current;
    };
    auto pushDraw = [](std::vector<MotionDraw>& out,
                       const OpaqueDraw& draw,
                       const Matrix4& prevMvp,
                       std::uint32_t prevSkinOffset) {
        MotionDraw motion;
        motion.mesh = draw.mesh;
        motion.indexOffset = draw.indexOffset;
        motion.indexCount = draw.indexCount;
        motion.skinOffset = draw.terrain ? 0u : draw.skinOffset;
        motion.prevSkinOffset = draw.terrain ? 0u : prevSkinOffset;
        motion.mvp = draw.push.mvp;
        motion.prevMvp = prevMvp;
        out.push_back(motion);
    };
    // What each draw was in the two histories: looked up for every draw on the pool, since
    // nothing is written until all are done. The draws are then taken in order.
    const std::uint32_t drawCount = static_cast<std::uint32_t>(m_opaqueDraws.size());
    const bool spreadMotion = drawCount >= kMotionSpread || spreadAll();
    m_motionProbes.resize(drawCount);
    parallelFor(drawCount, spreadMotion ? kMotionGrain : drawCount, [&](std::uint32_t begin, std::uint32_t end, unsigned) {
        for (std::uint32_t i = begin; i < end; ++i)
        {
            const OpaqueDraw& draw = m_opaqueDraws[i];
            MotionProbe probe;
            if (draw.motionObject && draw.mesh)
            {
                const MotionKey key{draw.motionObject, draw.motionSlot};
                const Matrix4* pose = draw.poseCount > 0 ? &m_framePoses[draw.poseFirst] : nullptr;
                const auto found = prevWorlds.find(key);
                const bool known = found != prevWorlds.end();
                const bool moved =
                    known && std::memcmp(found->second.m, draw.push.model.m, sizeof(draw.push.model.m)) != 0;
                const Matrix4* prevPose = pose ? prevPoses.find(key, draw.poseCount) : nullptr;
                const bool posed = prevPose && !samePose(prevPose, pose, draw.poseCount);
                probe.inHistory = history && (moved || posed);
                probe.prevWorld = known ? &found->second : nullptr;
                probe.prevPose = posed ? prevPose : nullptr;
                // Motion blur streaks a mesh whose world matrix changed, with its pose's
                // motion in it. A limb that moves while the node stands still does not
                // streak: the blur gathers along each pixel's own motion and so stops at the
                // silhouette in a hard edge, which shows where a limb crosses the body. Not in
                // a frame that is not shown: what was presented last is another camera's.
                if (m_presentedValid && !m_hiddenFrame)
                {
                    const auto presented = m_presentedWorld.find(key);
                    probe.shifted =
                        presented != m_presentedWorld.end() &&
                        std::memcmp(presented->second.m, draw.push.model.m, sizeof(draw.push.model.m)) != 0;
                    if (probe.shifted)
                    {
                        const Matrix4* presentedPose = pose ? m_presentedPoses.find(key, draw.poseCount) : nullptr;
                        const bool reposed = presentedPose && !samePose(presentedPose, pose, draw.poseCount);
                        probe.presentedWorld = &presented->second;
                        probe.presentedPose = reposed ? presentedPose : nullptr;
                    }
                }
            }
            m_motionProbes[i] = probe;
        }
    });
    for (std::uint32_t i = 0; i < drawCount; ++i)
    {
        const OpaqueDraw& draw = m_opaqueDraws[i];
        const MotionProbe& probe = m_motionProbes[i];
        const MotionKey key{draw.motionObject, draw.motionSlot};
        if (probe.inHistory)
        {
            // This frame's jitter on the previous position too: the two then differ by the
            // motion alone.
            const Matrix4& previousWorld = probe.prevWorld ? *probe.prevWorld : draw.push.model;
            const Matrix4 prevMvp = jitteredClip(prevView * previousWorld, m_taaJitterNdc[0], m_taaJitterNdc[1]);
            const std::uint32_t prevSkinOffset =
                prevSkin(historyOffsets, key, probe.prevPose, draw.poseCount, draw.skinOffset);
            pushDraw(m_motionDraws, draw, prevMvp, prevSkinOffset);
            // Its ink line moves with it (drawHullMotion).
            m_hullMotion[key] = HullMotion{prevMvp, draw.terrain ? 0u : prevSkinOffset};
        }
        if (probe.shifted)
        {
            const Matrix4 shutterMvp =
                jitteredClip(presentedView * *probe.presentedWorld, m_taaJitterNdc[0], m_taaJitterNdc[1]);
            const std::uint32_t shutterSkin =
                prevSkin(presentedOffsets, key, probe.presentedPose, draw.poseCount, draw.skinOffset);
            pushDraw(m_shutterDraws, draw, shutterMvp, shutterSkin);
            m_hullShutter[key] = HullMotion{shutterMvp, draw.terrain ? 0u : shutterSkin};
        }
    }
    // The two histories are then written again, each by itself: they share nothing.
    ++m_motionStamp;
    const auto remember = [&](std::unordered_map<MotionKey, Matrix4, MotionKeyHash>& world, MotionPoses& poses) {
        world.clear();
        for (const OpaqueDraw& draw : m_opaqueDraws)
        {
            if (!draw.motionObject)
            {
                continue;
            }
            const MotionKey key{draw.motionObject, draw.motionSlot};
            world[key] = draw.push.model;
            if (draw.poseCount > 0)
            {
                poses.keep(key, &m_framePoses[draw.poseFirst], draw.poseCount, m_motionStamp);
            }
        }
        poses.sweep(m_motionStamp);
    };
    if (m_hiddenFrame)
    {
        // Not a frame the window shows: what was presented last stays what it was.
        remember(worlds, slotPoses);
        return;
    }
    parallelFor(2, spreadMotion ? 1u : 2u, [&](std::uint32_t begin, std::uint32_t end, unsigned) {
        for (std::uint32_t which = begin; which < end; ++which)
        {
            if (which == 0)
            {
                remember(worlds, slotPoses);
            }
            else
            {
                remember(m_presentedWorld, m_presentedPoses);
            }
        }
    });
    m_presentedViewProj = m_viewProjPlain;
    m_presentedValid = true;
}

void VulkanRenderSystem::drawMotion(VkCommandBuffer commandBuffer)
{
    const bool ready = m_targets.motionReady() && m_pipelines.motion() && m_pipelines.motionLayout() &&
                       m_targets.motionFramebuffer(m_frameIndex);
    if (!ready || !commandBuffer)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion vectors are missing; moving edges stay on the current frame");
        }
        m_motionDraws.clear();
        m_shutterDraws.clear();
        m_hullMotion.clear();
        m_hullShutter.clear();
        return;
    }

    VkClearValue clears[2]{};
    clears[0].color = {{-1.f, -1.f, -1.f, -1.f}};
    clears[1].depthStencil = {sceneClearDepth(drawToFarPlane()), 0};
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.motionPass();
    pass.framebuffer = m_targets.motionFramebuffer(m_frameIndex);
    pass.renderArea.extent = m_renderExtent;
    pass.clearValueCount = 2;
    pass.pClearValues = clears;
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);

    const VkDescriptorSet skin = m_descriptors.skinSet(m_frameIndex);
    if (skin && m_meshes)
    {
        auto drawList = [&](VkPipeline pipeline, const std::vector<MotionDraw>& draws) {
            if (!pipeline || draws.empty())
            {
                return;
            }
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            for (const MotionDraw& draw : draws)
            {
                if (!draw.mesh || draw.indexCount == 0)
                {
                    continue;
                }
                const VulkanGpuMesh* gpu = m_meshes->get(*draw.mesh);
                if (!gpu || !gpu->valid())
                {
                    continue;
                }
                MotionPush push;
                push.mvp = draw.mvp;
                push.prevMvp = draw.prevMvp;
                vkCmdPushConstants(
                    commandBuffer,
                    m_pipelines.motionLayout(),
                    VK_SHADER_STAGE_VERTEX_BIT,
                    0,
                    sizeof(push),
                    &push);
                // Set 0 is this frame's palette, set 1 the history's: the same skin set at
                // two offsets.
                const VkDescriptorSet sets[] = {skin, skin};
                const uint32_t skinOffsets[] = {draw.skinOffset, draw.prevSkinOffset};
                vkCmdBindDescriptorSets(
                    commandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    m_pipelines.motionLayout(),
                    0,
                    2,
                    sets,
                    2,
                    skinOffsets);
                const VkBuffer vertexBuffers[] = {gpu->vertexBuffer(), gpu->skinBuffer()};
                const VkDeviceSize vertexOffsets[] = {0, 0};
                vkCmdBindVertexBuffers(commandBuffer, 0, 2, vertexBuffers, vertexOffsets);
                vkCmdBindIndexBuffer(commandBuffer, gpu->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(commandBuffer, draw.indexCount, 1, draw.indexOffset, 0, 0);
            }
        };
        drawList(m_pipelines.motion(), m_motionDraws);
        drawList(m_pipelines.motionShutter(), m_shutterDraws);
    }
    if (m_virtualMotionReady)
    {
        // The virtual geometry that moved: the rasterizer's clusters again, then the pixels
        // the compute programs drew, both pairs of the target at once.
        if (const VkBuffer visible = m_compute.buffer(m_virtualDraw.visible))
        {
            m_virtual.bind(commandBuffer, m_frameIndex);
            VulkanVirtualGeometry::Push push{};
            push.params[3] = 1.f;
            push.size[0] = static_cast<float>(m_virtualDraw.width);
            push.size[1] = static_cast<float>(m_virtualDraw.height);
            push.size[2] = 1.f;
            push.size[3] = static_cast<float>(m_virtualDraw.hardwareFirst);
            // The clusters once, or in a frame with a material of two sides once for each
            // kind; then the pixels, told nothing of that.
            for (const bool twoSided : {false, true})
            {
                if (twoSided && !m_virtualTwoSided)
                {
                    break;
                }
                push.params[0] =
                    !m_virtualTwoSided ? 0.f : (twoSided ? VulkanVirtualGeometry::kDrawTwoSided : VulkanVirtualGeometry::kDrawOneSided);
                vkCmdPushConstants(commandBuffer, m_virtual.layout(), VulkanVirtualGeometry::kPushStages, 0, sizeof(push), &push);
                m_virtual.drawMotionClusters(commandBuffer, visible, m_virtualDraw.hardwareArgs, twoSided);
                recordPassDraw();
            }
            push.params[0] = 0.f;
            vkCmdPushConstants(commandBuffer, m_virtual.layout(), VulkanVirtualGeometry::kPushStages, 0, sizeof(push), &push);
            m_virtual.drawMotionPixels(commandBuffer);
            recordPassDraw();
        }
        m_virtualMotionReady = false;
    }
    vkCmdEndRenderPass(commandBuffer);
    m_motionDraws.clear();
    m_shutterDraws.clear();
    m_motionDrawn = true;
}

void VulkanRenderSystem::drawHullMotion(VkCommandBuffer commandBuffer)
{
    const bool any = !m_hullMotion.empty() || !m_hullShutter.empty();
    const bool ready = m_motionDrawn && m_targets.motionLoadPass() && m_targets.motionFramebuffer(m_frameIndex) &&
                       m_pipelines.motionHullLayout() && m_meshes;
    if (!any || !ready || !commandBuffer)
    {
        if (any && !m_pipelines.motionHull())
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Ink line motion is missing; a moving line stays on the current frame under TAA");
            }
        }
        m_hullMotion.clear();
        m_hullShutter.clear();
        return;
    }
    const VkDescriptorSet skin = m_descriptors.skinSet(m_frameIndex);
    if (!skin)
    {
        m_hullMotion.clear();
        m_hullShutter.clear();
        return;
    }

    // The pass loads what drawMotion wrote and tests against the depth the transparent pass
    // wrote; its own dependencies are the motion pass's (motionLoadPass), which do not name
    // the load.
    VkMemoryBarrier loadBarrier{};
    loadBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    loadBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    loadBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        0,
        1,
        &loadBarrier,
        0,
        nullptr,
        0,
        nullptr);

    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.motionLoadPass();
    pass.framebuffer = m_targets.motionFramebuffer(m_frameIndex);
    pass.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);

    // motion_hull.vert's push block.
    struct MotionHullPush
    {
        Matrix4 mvp;
        Matrix4 prevMvp;
        float invResolution[2];
        float width;
        float focal;
        float dissolve;
        float dissolveStyle;
        float sweepMinY;
        float sweepHeight;
    };
    static_assert(sizeof(MotionHullPush) == VulkanPipelines::kMotionHullPushSize, "motion_hull push block");
    const float invWidth = m_renderExtent.width > 0 ? 1.f / static_cast<float>(m_renderExtent.width) : 0.f;
    const float invHeight = m_renderExtent.height > 0 ? 1.f / static_cast<float>(m_renderExtent.height) : 0.f;
    // Red and green against the history, then blue and alpha against the presented frame,
    // each with the pipeline that writes only its pair (motion.frag's two pipelines).
    const auto drawList = [&](VkPipeline pipeline,
                              const std::unordered_map<MotionKey, HullMotion, MotionKeyHash>& motions) {
        if (!pipeline || motions.empty())
        {
            return;
        }
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        for (const TransparentDraw& draw : m_transparentDraws)
        {
            if (!draw.motionObject || !draw.mesh || draw.shader != "outline_hull")
            {
                continue;
            }
            const auto found = motions.find(MotionKey{draw.motionObject, draw.motionSlot});
            const VulkanGpuMesh* gpu = found != motions.end() ? m_meshes->get(*draw.mesh) : nullptr;
            if (!gpu || !gpu->valid())
            {
                continue;
            }
            MotionHullPush push{};
            push.mvp = m_projection * m_view * draw.world;
            push.prevMvp = found->second.prevMvp;
            push.invResolution[0] = invWidth;
            push.invResolution[1] = invHeight;
            push.width = draw.color[3];
            push.focal = m_projection.m[5];
            push.dissolve = draw.dissolve;
            push.dissolveStyle = draw.dissolveStyle;
            dissolveSweepBounds(draw.mesh->bounds(), push.sweepMinY, push.sweepHeight);
            vkCmdPushConstants(
                commandBuffer,
                m_pipelines.motionHullLayout(),
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(push),
                &push);
            // Set 0 is this frame's palette, set 1 the earlier one: the same skin set at two
            // offsets, as drawMotion binds them.
            const VkDescriptorSet sets[] = {skin, skin};
            const uint32_t skinOffsets[] = {draw.skinOffset, found->second.prevSkinOffset};
            vkCmdBindDescriptorSets(
                commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.motionHullLayout(),
                0,
                2,
                sets,
                2,
                skinOffsets);
            const VkBuffer vertexBuffers[] = {gpu->vertexBuffer(), gpu->skinBuffer()};
            const VkDeviceSize vertexOffsets[] = {0, 0};
            vkCmdBindVertexBuffers(commandBuffer, 0, 2, vertexBuffers, vertexOffsets);
            vkCmdBindIndexBuffer(commandBuffer, gpu->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(commandBuffer, draw.indexCount, 1, draw.indexOffset, 0, 0);
        }
    };
    drawList(m_pipelines.motionHull(), m_hullMotion);
    drawList(m_pipelines.motionHullShutter(), m_hullShutter);
    vkCmdEndRenderPass(commandBuffer);
    m_hullMotion.clear();
    m_hullShutter.clear();
    m_motionDrawn = false;
}

void VulkanRenderSystem::drawOutlineMask(VkCommandBuffer commandBuffer)
{
    m_outlineMasked = false;
    const bool virtualOutline = m_virtualOutline;
    m_virtualOutline = false;
    if (m_outlineDraws.empty() && !virtualOutline)
    {
        return;
    }
    const bool ready = m_targets.outlineReady() && m_pipelines.outline() && m_pipelines.outlineLayout() &&
                       m_targets.outlineFramebuffer(m_frameIndex);
    if (!ready || !commandBuffer)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Selection outline is missing");
        }
        m_outlineDraws.clear();
        return;
    }

    VkClearValue clears[2]{};
    clears[0].color = {{0.f, 0.f, 0.f, 0.f}};
    clears[1].depthStencil = {sceneClearDepth(drawToFarPlane()), 0};
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.outlinePass();
    pass.framebuffer = m_targets.outlineFramebuffer(m_frameIndex);
    pass.renderArea.extent = m_renderExtent;
    pass.clearValueCount = 2;
    pass.pClearValues = clears;
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);

    const VkDescriptorSet skin = m_descriptors.skinSet(m_frameIndex);
    if (skin && m_meshes)
    {
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.outline());
        for (const OutlineDraw& draw : m_outlineDraws)
        {
            if (!draw.mesh || draw.indexCount == 0)
            {
                continue;
            }
            const VulkanGpuMesh* gpu = m_meshes->get(*draw.mesh);
            if (!gpu || !gpu->valid())
            {
                continue;
            }
            OutlinePush push{};
            // The ring is drawn on the resolved picture, which does not carry the jitter.
            push.mvp = jitteredClip(draw.mvp, -m_taaJitterNdc[0], -m_taaJitterNdc[1]);
            push.model = draw.model;
            push.color[0] = draw.color[0];
            push.color[1] = draw.color[1];
            push.color[2] = draw.color[2];
            push.color[3] = 1.f;
            push.lodFade = draw.lodFade;
            push.lodInvert = draw.lodInvert;
            push.dissolve = draw.dissolve;
            push.dissolveStyle = draw.dissolveStyle;
            dissolveSweepBounds(draw.mesh->bounds(), push.sweepMinY, push.sweepHeight);
            vkCmdPushConstants(
                commandBuffer,
                m_pipelines.outlineLayout(),
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(push),
                &push);
            const uint32_t skinOffset = draw.skinOffset;
            vkCmdBindDescriptorSets(
                commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.outlineLayout(),
                0,
                1,
                &skin,
                1,
                &skinOffset);
            const VkBuffer vertexBuffers[] = {gpu->vertexBuffer(), gpu->skinBuffer()};
            const VkDeviceSize vertexOffsets[] = {0, 0};
            vkCmdBindVertexBuffers(commandBuffer, 0, 2, vertexBuffers, vertexOffsets);
            vkCmdBindIndexBuffer(commandBuffer, gpu->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(commandBuffer, draw.indexCount, 1, draw.indexOffset, 0, 0);
            recordIndexedDraw(m_frameStats.drawsTransparent, draw.indexCount);
        }
        m_outlineMasked = m_outlineMasked || !m_outlineDraws.empty();
    }
    if (virtualOutline)
    {
        if (const VkBuffer visible = m_compute.buffer(m_virtualDraw.visible))
        {
            pushVirtualOverlay(commandBuffer, 4.f);
            m_virtual.drawMask(commandBuffer, visible, m_virtualDraw.hardwareArgs);
            recordPassDraw();
            m_outlineMasked = true;
        }
    }
    vkCmdEndRenderPass(commandBuffer);
    m_outlineDraws.clear();
}

void VulkanRenderSystem::flushOpaque()
{
    if (!m_frameOpen)
    {
        m_opaqueDraws.clear();
        m_framePoses.clear();
        m_overdrawDraws.clear();
        return;
    }
    collectMotion();
    if (m_opaqueDraws.empty() || !debugOverdraw())
    {
        m_overdrawDraws.clear();
    }
    if (m_opaqueDraws.empty())
    {
        return;
    }

    Frame& frame = m_frames[m_frameIndex];
    const VkPipeline depthPipeline = m_pipelines.depthPrepass();
    if (!depthPipeline)
    {
        if (!m_depthPrepassFallback)
        {
            logError("Depth pre-pass pipeline failed; drawing the base pass with greater-or-equal");
            m_depthPrepassFallback = true;
        }
        for (OpaqueDraw& draw : m_opaqueDraws)
        {
            if (draw.bucket == OpaqueBucket::Prepassed)
            {
                draw.bucket = OpaqueBucket::Small;
            }
        }
    }
    else
    {
        for (OpaqueDraw& draw : m_opaqueDraws)
        {
            if (draw.bucket != OpaqueBucket::Prepassed)
            {
                continue;
            }
            if (!m_pipelines.geometryEqual(draw.shaderName, draw.doubleSided))
            {
                if (!m_depthPrepassFallback)
                {
                    logError("Depth-equal pipeline failed; drawing that mesh with greater-or-equal");
                    m_depthPrepassFallback = true;
                }
                draw.bucket = OpaqueBucket::Small;
            }
        }
    }

    // The bucket is final now (a failed prepass pipeline demoted it above): resolve each base
    // pipeline once instead of looking it up by name per draw.
    for (OpaqueDraw& draw : m_opaqueDraws)
    {
        draw.pipeline = draw.bucket == OpaqueBucket::Prepassed
                            ? m_pipelines.geometryEqual(draw.shaderName, draw.doubleSided)
                            : m_pipelines.geometry(draw.shaderName, draw.doubleSided);
    }
    // Bucket first (Prepassed last, drawn EQUAL). Inside a bucket, group by pipeline, then the
    // material's texture set, then mesh, so consecutive draws rebind as little as possible.
    parallelStableSort(m_opaqueDraws, m_opaqueSortScratch, [](const OpaqueDraw& a, const OpaqueDraw& b) {
        if (a.bucket != b.bucket)
        {
            return static_cast<int>(a.bucket) < static_cast<int>(b.bucket);
        }
        if (a.pipeline != b.pipeline)
        {
            return std::less<VkPipeline>()(a.pipeline, b.pipeline);
        }
        if (a.textures != b.textures)
        {
            return std::less<VkDescriptorSet>()(a.textures, b.textures);
        }
        if (a.mesh != b.mesh)
        {
            return std::less<const Mesh*>()(a.mesh, b.mesh);
        }
        // Past the mesh the order only has to put identical draws side by side, so
        // buildOpaqueBatches can turn each run into one instanced draw.
        if (a.indexOffset != b.indexOffset)
        {
            return a.indexOffset < b.indexOffset;
        }
        if (a.skinOffset != b.skinOffset)
        {
            return a.skinOffset < b.skinOffset;
        }
        return std::memcmp(
                   a.push.color,
                   b.push.color,
                   sizeof(GeometryPushConstants) - offsetof(GeometryPushConstants, color)) < 0;
    });
    buildOpaqueBatches();
    if (debugOverdraw())
    {
        m_overdrawDraws = m_opaqueDraws;
    }

    if (depthPipeline)
    {
        OpaqueBindState prepassState;
        for (const OpaqueBatch& batch : m_opaqueBatches)
        {
            const OpaqueDraw& draw = m_opaqueDraws[batch.first];
            if (draw.bucket != OpaqueBucket::Prepassed)
            {
                continue;
            }
            // Terrain vertices are not skinned. Offset 0 is the empty palette.
            drawOpaqueCommand(
                frame.commandBuffer,
                draw,
                depthPipeline,
                draw.terrain ? 0u : draw.skinOffset,
                prepassState,
                batch);
        }
    }

    OpaqueBindState baseState;
    for (const OpaqueBatch& batch : m_opaqueBatches)
    {
        const OpaqueDraw& draw = m_opaqueDraws[batch.first];
        if (drawOpaqueCommand(frame.commandBuffer, draw, draw.pipeline, draw.skinOffset, baseState, batch))
        {
            // One draw call. The triangle count covers every instance.
            recordIndexedDraw(m_frameStats.drawsOpaque, draw.indexCount * batch.count);
        }
    }
    m_opaqueDraws.clear();
    m_framePoses.clear();
    m_opaqueBatches.clear();
}

void VulkanRenderSystem::buildOpaqueBatches()
{
    m_opaqueBatches.clear();
    // Everything a draw sends except its two matrices. A skinned mesh has its own palette
    // offset, so it never matches another draw and stays single.
    const auto same = [](const OpaqueDraw& a, const OpaqueDraw& b) {
        return a.bucket == b.bucket && a.pipeline == b.pipeline && a.textures == b.textures && a.mesh == b.mesh &&
               a.indexOffset == b.indexOffset && a.indexCount == b.indexCount && a.skinOffset == b.skinOffset &&
               a.terrain == b.terrain &&
               std::memcmp(
                   a.push.color,
                   b.push.color,
                   sizeof(GeometryPushConstants) - offsetof(GeometryPushConstants, color)) == 0;
    };
    const std::uint32_t total = static_cast<std::uint32_t>(m_opaqueDraws.size());
    for (std::uint32_t first = 0; first < total;)
    {
        std::uint32_t end = first + 1;
        while (end < total && same(m_opaqueDraws[first], m_opaqueDraws[end]))
        {
            ++end;
        }
        OpaqueBatch batch;
        batch.first = first;
        batch.count = end - first;
        InstanceRecord* worlds = nullptr;
        if (batch.count > 1)
        {
            batch.firstInstance = reserveInstances(batch.count, worlds);
        }
        if (worlds)
        {
            for (std::uint32_t i = 0; i < batch.count; ++i)
            {
                // push.mvp is what this draw would send alone, and what its overlay passes
                // send: the batch has to land on the same depth, to the bit.
                worlds[i].world = m_opaqueDraws[first + i].push.model;
                worlds[i].mvp = m_opaqueDraws[first + i].push.mvp;
            }
            m_opaqueBatches.push_back(batch);
        }
        else
        {
            // One mesh, or the instance buffer is full: each draw keeps its push constants.
            for (std::uint32_t i = first; i < end; ++i)
            {
                OpaqueBatch single;
                single.first = i;
                m_opaqueBatches.push_back(single);
            }
        }
        first = end;
    }
}

bool VulkanRenderSystem::ensureGpuStampPools()
{
    if (m_gpuStampsUnsupported || !m_device.device())
    {
        return false;
    }
    if (m_timestampValidBits == 0)
    {
        std::uint32_t familyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(m_device.physicalDevice(), &familyCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(familyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(
            m_device.physicalDevice(), &familyCount, families.data());
        const std::uint32_t family = m_device.graphicsFamily();
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(m_device.physicalDevice(), &properties);
        m_timestampPeriod = properties.limits.timestampPeriod;
        if (family >= familyCount || families[family].timestampValidBits == 0 || m_timestampPeriod <= 0.f)
        {
            m_gpuStampsUnsupported = true;
            logError("GPU timestamps are unavailable");
            return false;
        }
        m_timestampValidBits = families[family].timestampValidBits;
    }
    for (Frame& frame : m_frames)
    {
        if (frame.gpuStamp)
        {
            continue;
        }
        VkQueryPoolCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        info.queryType = VK_QUERY_TYPE_TIMESTAMP;
        info.queryCount = kGpuStampCount;
        if (!vkCheck(vkCreateQueryPool(m_device.device(), &info, nullptr, &frame.gpuStamp), "vkCreateQueryPool"))
        {
            frame.gpuStamp = VK_NULL_HANDLE;
            m_gpuStampsUnsupported = true;
            return false;
        }
    }
    return m_frames[m_frameIndex].gpuStamp != VK_NULL_HANDLE;
}

void VulkanRenderSystem::collectGpuStampResults()
{
    Frame& frame = m_frames[m_frameIndex];
    if (!frame.gpuStamp || frame.gpuStampMask != (1u << kGpuStampCount) - 1u || m_timestampPeriod <= 0.f)
    {
        return;
    }
    frame.gpuStampMask = 0;
    std::uint64_t ticks[kGpuStampCount]{};
    const VkResult result = vkGetQueryPoolResults(
        m_device.device(),
        frame.gpuStamp,
        0,
        kGpuStampCount,
        sizeof(ticks),
        ticks,
        sizeof(std::uint64_t),
        VK_QUERY_RESULT_64_BIT);
    if (result != VK_SUCCESS)
    {
        return;
    }
    const std::uint64_t mask = m_timestampValidBits >= 64
                                   ? ~std::uint64_t{0}
                                   : (std::uint64_t{1} << m_timestampValidBits) - 1u;
    auto milliseconds = [&](std::uint32_t later, std::uint32_t earlier) {
        const std::uint64_t a = ticks[earlier] & mask;
        const std::uint64_t b = ticks[later] & mask;
        if (b < a)
        {
            return 0.f;
        }
        return static_cast<float>(
            (static_cast<double>(b - a) * static_cast<double>(m_timestampPeriod)) / 1.0e6);
    };
    m_frameStats.gpuGeometryMs =
        milliseconds(kGpuStampAfterScene, kGpuStampStart) +
        milliseconds(kGpuStampAfterTransparent, kGpuStampAfterLight);
    m_frameStats.gpuShadowMs = milliseconds(kGpuStampAfterShadow, kGpuStampAfterScene);
    m_frameStats.gpuLightMs = milliseconds(kGpuStampAfterLight, kGpuStampAfterShadow);
    m_frameStats.gpuBloomMs = milliseconds(kGpuStampAfterBloom, kGpuStampAfterTransparent);
    m_frameStats.gpuPostMs = milliseconds(kGpuStampAfterPost, kGpuStampAfterBloom);
}

void VulkanRenderSystem::writeGpuStamp(std::uint32_t index)
{
    if (index >= kGpuStampCount)
    {
        return;
    }
    Frame& frame = m_frames[m_frameIndex];
    if (!frame.gpuStamp || !frame.commandBuffer)
    {
        return;
    }
    vkCmdWriteTimestamp(
        frame.commandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, frame.gpuStamp, index);
    frame.gpuStampMask |= 1u << index;
}

bool VulkanRenderSystem::ensureOcclusionPools()
{
    if (!m_device.device() || !m_device.occlusionQueryPrecise())
    {
        return false;
    }
    for (Frame& frame : m_frames)
    {
        if (frame.occlusion)
        {
            continue;
        }
        VkQueryPoolCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        info.queryType = VK_QUERY_TYPE_OCCLUSION;
        info.queryCount = kMaxOcclusionQueries;
        if (!vkCheck(vkCreateQueryPool(m_device.device(), &info, nullptr, &frame.occlusion), "vkCreateQueryPool"))
        {
            frame.occlusion = VK_NULL_HANDLE;
            return false;
        }
    }
    return m_frames[m_frameIndex].occlusion != VK_NULL_HANDLE;
}

void VulkanRenderSystem::collectOcclusionResults()
{
    Frame& frame = m_frames[m_frameIndex];
    if (!frame.occlusion || frame.occlusionIssued == 0 || frame.occlusionIssuedKeys.empty())
    {
        return;
    }
    const std::uint32_t count =
        std::min(frame.occlusionIssued, static_cast<std::uint32_t>(frame.occlusionIssuedKeys.size()));
    std::vector<std::uint64_t> samples(count);
    const VkResult result = vkGetQueryPoolResults(
        m_device.device(),
        frame.occlusion,
        0,
        count,
        samples.size() * sizeof(std::uint64_t),
        samples.data(),
        sizeof(std::uint64_t),
        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    frame.occlusionIssued = 0;
    if (result != VK_SUCCESS)
    {
        frame.occlusionIssuedKeys.clear();
        if (!m_occlusionLogged)
        {
            logError("Occlusion query results were not ready");
            m_occlusionLogged = true;
        }
        return;
    }

    for (std::uint32_t i = 0; i < count; ++i)
    {
        const OcclusionIssued& issued = frame.occlusionIssuedKeys[i];
        m_occlusion.store(
            issued.key, samples[i] == 0, issued.box, frame.occlusionCameraPos, frame.occlusionCameraAxis);
    }
    frame.occlusionIssuedKeys.clear();
}

bool VulkanRenderSystem::occlusionHides(const OcclusionKey& key, const Aabb& worldBounds) const
{
    if (!m_device.occlusionQueryPrecise())
    {
        return false;
    }
    const vector3 axis{m_view.m[2], m_view.m[6], m_view.m[10]};
    return m_occlusion.hides(key, worldBounds, m_cameraPos, axis);
}

void VulkanRenderSystem::issueOcclusionQueries()
{
    if (!m_frameOpen)
    {
        m_occlusionRequests.clear();
        return;
    }
    Frame& frame = m_frames[m_frameIndex];
    if (!m_device.occlusionQueryPrecise() || !frame.occlusion || m_occlusionRequests.empty())
    {
        // This frame reset the pool and will not begin queries. The previous results were already read.
        frame.occlusionIssued = 0;
        frame.occlusionIssuedKeys.clear();
        m_occlusionRequests.clear();
        return;
    }
    const VkPipeline pipeline = m_pipelines.occlusionBox();
    if (!pipeline || !m_pipelines.occlusionLayout())
    {
        if (!m_occlusionLogged)
        {
            logError("Occlusion box pipeline failed; camera draws stay unculled");
            m_occlusionLogged = true;
        }
        frame.occlusionIssued = 0;
        frame.occlusionIssuedKeys.clear();
        m_occlusionRequests.clear();
        return;
    }

    const std::uint32_t tested = std::min(static_cast<std::uint32_t>(m_occlusionRequests.size()), kMaxOcclusionQueries);
    if (m_occlusionRequests.size() > tested)
    {
        const vector3 camera = m_cameraPos;
        std::nth_element(
            m_occlusionRequests.begin(),
            m_occlusionRequests.begin() + static_cast<std::ptrdiff_t>(tested),
            m_occlusionRequests.end(),
            [&](const OcclusionRequest& a, const OcclusionRequest& b) {
                return occlusionCenterDistanceSquared(camera, a.bounds) >
                       occlusionCenterDistanceSquared(camera, b.bounds);
            });
    }

    struct OcclusionPush
    {
        Matrix4 viewProj;
        float boxMin[4]{};
        float boxMax[4]{};
    };
    static_assert(sizeof(OcclusionPush) == 96, "occlusion box push constants");

    vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    const Matrix4 viewProj = m_projection * m_view;
    frame.occlusionIssuedKeys.clear();
    frame.occlusionIssuedKeys.reserve(tested);
    for (std::uint32_t i = 0; i < tested; ++i)
    {
        const OcclusionRequest& request = m_occlusionRequests[i];
        Aabb box = request.bounds;
        padOcclusionAabb(box, m_cameraPos);
        OcclusionPush push{};
        push.viewProj = viewProj;
        push.boxMin[0] = box.min.x;
        push.boxMin[1] = box.min.y;
        push.boxMin[2] = box.min.z;
        push.boxMax[0] = box.max.x;
        push.boxMax[1] = box.max.y;
        push.boxMax[2] = box.max.z;
        vkCmdPushConstants(
            frame.commandBuffer,
            m_pipelines.occlusionLayout(),
            VK_SHADER_STAGE_VERTEX_BIT,
            0,
            sizeof(push),
            &push);
        vkCmdBeginQuery(frame.commandBuffer, frame.occlusion, i, VK_QUERY_CONTROL_PRECISE_BIT);
        vkCmdDraw(frame.commandBuffer, 36, 1, 0, 0);
        vkCmdEndQuery(frame.commandBuffer, frame.occlusion, i);

        OcclusionIssued issued;
        issued.key = request.key;
        issued.box = box;
        frame.occlusionIssuedKeys.push_back(issued);
    }
    frame.occlusionIssued = tested;
    frame.occlusionCameraPos = m_cameraPos;
    frame.occlusionCameraAxis = vector3{m_view.m[2], m_view.m[6], m_view.m[10]};
    m_occlusionRequests.clear();
}

bool VulkanRenderSystem::copyNormalForDecals(VkCommandBuffer commandBuffer)
{
    GpuTexture* srcTex = m_targets.normal(m_frameIndex);
    GpuTexture* dstTex = m_targets.normalSample(m_frameIndex);
    if (!srcTex || !dstTex || srcTex->width() <= 0 || srcTex->height() <= 0 || srcTex->width() != dstTex->width() ||
        srcTex->height() != dstTex->height())
    {
        return false;
    }
    auto* src = static_cast<VulkanGpuTexture*>(srcTex);
    auto* dst = static_cast<VulkanGpuTexture*>(dstTex);
    if (!src->image() || !dst->image())
    {
        return false;
    }

    const bool first = m_normalCopyImage[m_frameIndex] != dst->image();
    m_normalCopyImage[m_frameIndex] = dst->image();
    auto fillBarrier = [](VkImageMemoryBarrier& barrier,
                          VkImage image,
                          VkImageLayout oldLayout,
                          VkImageLayout newLayout,
                          VkAccessFlags srcAccess,
                          VkAccessFlags dstAccess) {
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = oldLayout;
        barrier.newLayout = newLayout;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;
        barrier.srcAccessMask = srcAccess;
        barrier.dstAccessMask = dstAccess;
    };

    VkImageMemoryBarrier toCopy[2]{};
    fillBarrier(
        toCopy[0],
        src->image(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT,
        VK_ACCESS_TRANSFER_READ_BIT);
    fillBarrier(
        toCopy[1],
        dst->image(),
        first ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        first ? 0 : VK_ACCESS_SHADER_READ_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT);
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT |
            (first ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT),
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        2,
        toCopy);

    VkImageCopy region{};
    region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.srcSubresource.layerCount = 1;
    region.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.dstSubresource.layerCount = 1;
    region.extent = {static_cast<uint32_t>(srcTex->width()), static_cast<uint32_t>(srcTex->height()), 1};
    vkCmdCopyImage(
        commandBuffer,
        src->image(),
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        dst->image(),
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1,
        &region);

    VkImageMemoryBarrier toSample[2]{};
    fillBarrier(
        toSample[0],
        src->image(),
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_TRANSFER_READ_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT);
    fillBarrier(
        toSample[1],
        dst->image(),
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT);
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        2,
        toSample);
    return true;
}

void VulkanRenderSystem::drawDecals(VkCommandBuffer commandBuffer)
{
    if (m_decalDraws.empty())
    {
        return;
    }
    const VkPipeline pipeline = m_pipelines.decal();
    const VkFramebuffer framebuffer = m_targets.decalFramebuffer(m_frameIndex);
    static bool decalLogged = false;
    if (!pipeline || !framebuffer || !m_pipelines.decalLayout())
    {
        if (!decalLogged)
        {
            decalLogged = true;
            logError("Decal pipeline is missing; decals will not draw");
        }
        m_decalDraws.clear();
        return;
    }

    bool anyNormal = false;
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_targets.decalPass();
    pass.framebuffer = framebuffer;
    pass.renderArea.extent = m_renderExtent;
    vkCmdBeginRenderPass(commandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setRenderViewport(commandBuffer);

    const Matrix4 viewProj = m_projection * m_view;
    for (const DecalDraw& draw : m_decalDraws)
    {
        if (draw.normal)
        {
            anyNormal = true;
        }
        DecalPush push{};
        if (!fillDecalPush(push, viewProj, draw.world, draw.local, draw.color))
        {
            continue;
        }
        Texture* albedo = draw.albedo ? draw.albedo : m_white.get();
        const VkDescriptorSet material =
            m_descriptors.materialSet(albedo, m_flatNormal.get(), m_white.get(), m_white.get());
        if (!material)
        {
            continue;
        }
        const VkDescriptorSet sets[] = {
            m_descriptors.frameSet(m_frameIndex), m_descriptors.debugSet(m_frameIndex), material};
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(
            commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.decalLayout(), 0, 3, sets, 0, nullptr);
        vkCmdPushConstants(
            commandBuffer,
            m_pipelines.decalLayout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(push),
            &push);
        vkCmdDraw(commandBuffer, static_cast<uint32_t>(kDecalBoxVertexCount), 1, 0, 0);
        recordPassDraw();
    }
    vkCmdEndRenderPass(commandBuffer);

    const VkPipeline normalPipeline = m_pipelines.decalNormal();
    const VkFramebuffer normalFramebuffer = m_targets.decalNormalFramebuffer(m_frameIndex);
    static bool normalLogged = false;
    if (anyNormal && (!normalPipeline || !normalFramebuffer || !copyNormalForDecals(commandBuffer)))
    {
        if (!normalLogged)
        {
            normalLogged = true;
            logError("Decal normal pipeline failed; normal decals will not draw");
        }
        anyNormal = false;
    }
    if (anyNormal)
    {
        VkRenderPassBeginInfo normalPass{};
        normalPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        normalPass.renderPass = m_targets.decalNormalPass();
        normalPass.framebuffer = normalFramebuffer;
        normalPass.renderArea.extent = m_renderExtent;
        vkCmdBeginRenderPass(commandBuffer, &normalPass, VK_SUBPASS_CONTENTS_INLINE);
        setRenderViewport(commandBuffer);
        for (const DecalDraw& draw : m_decalDraws)
        {
            if (!draw.normal)
            {
                continue;
            }
            DecalPush push{};
            if (!fillDecalPush(push, viewProj, draw.world, draw.local, draw.color))
            {
                continue;
            }
            Texture* albedo = draw.albedo ? draw.albedo : m_white.get();
            const VkDescriptorSet material =
                m_descriptors.materialSet(albedo, draw.normal, m_white.get(), m_white.get());
            if (!material)
            {
                continue;
            }
            const VkDescriptorSet sets[] = {
                m_descriptors.frameSet(m_frameIndex), m_descriptors.debugSet(m_frameIndex), material};
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, normalPipeline);
            vkCmdBindDescriptorSets(
                commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                m_pipelines.decalLayout(),
                0,
                3,
                sets,
                0,
                nullptr);
            vkCmdPushConstants(
                commandBuffer,
                m_pipelines.decalLayout(),
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(push),
                &push);
            vkCmdDraw(commandBuffer, static_cast<uint32_t>(kDecalBoxVertexCount), 1, 0, 0);
            recordPassDraw();
        }
        vkCmdEndRenderPass(commandBuffer);
    }
    m_decalDraws.clear();
}

void VulkanRenderSystem::endFrame()
{
    if (!m_frameOpen)
    {
        // No frame to hide: the next one is shown.
        m_hiddenFrame = false;
        m_frameTarget = nullptr;
        return;
    }

    Frame& frame = m_frames[m_frameIndex];
    // A batch nobody closed.
    endMeshBatch();
    // The simulation of the frame, then the pass everything is drawn into. What the virtual
    // geometry kept for after the frame's meshes runs there when this frame stops for it
    // (splitGeometryPass), and here, after the rest, when it does not.
    const bool sceneDepthSplit =
        m_virtualPending && m_virtualDraw.sceneDepth != 0 && m_virtualDraw.sceneDepthPitch >= m_renderExtent.width &&
        m_compute.hasAfterScene() && m_compute.buffer(m_virtualDraw.sceneDepth) != VK_NULL_HANDLE &&
        m_targets.geometryLoadPass() != VK_NULL_HANDLE && m_targets.depthImage(m_frameIndex) != VK_NULL_HANDLE;
    m_compute.record(frame.commandBuffer, m_frameIndex);
    if (!sceneDepthSplit)
    {
        m_compute.recordAfterScene(frame.commandBuffer, m_frameIndex);
    }
    beginGeometryPass();
    runSkinJobs();
    prepareScreenOcclusion();
    // Like the occlusion views, before any pass binds the debug set.
    syncSkyCube();
    if (debugOverdraw())
    {
        const uint32_t width = m_renderExtent.width;
        const uint32_t height = m_renderExtent.height;
        const bool images = m_textureFactory &&
                            (m_targets.overdrawReady() ||
                             m_targets.ensureOverdraw(m_device, *m_textureFactory, width, height));
        bool ready = images && m_pipelines.overdrawGequal() && m_pipelines.overdrawEqual() &&
                     m_pipelines.overdrawView() && m_pipelines.overdrawLayout();
        if (ready)
        {
            m_descriptors.writeOverdraw(m_frameIndex, m_targets.overdrawColorView(m_frameIndex));
            ready = m_descriptors.overdrawSet(m_frameIndex) != VK_NULL_HANDLE;
        }
        if (!ready)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Quad overdraw view is missing");
            }
            setDebugOverdraw(false);
        }
    }
    flushOpaque();
    drawInstanced(frame.commandBuffer);
    if (sceneDepthSplit)
    {
        splitGeometryPass(frame.commandBuffer);
    }
    drawVirtual(frame.commandBuffer);
    issueOcclusionQueries();
    vkCmdEndRenderPass(frame.commandBuffer);
    drawMotion(frame.commandBuffer);
    if (!debugGBuffer() && !debugOverdraw())
    {
        drawOutlineMask(frame.commandBuffer);
    }
    else
    {
        m_outlineDraws.clear();
        m_outlineMasked = false;
    }
    {
        // The lighting pass reads one cluster per pixel instead of drawing a volume per light.
        const int lightCount = static_cast<int>(m_frameUbo.lightCount[0]);
        buildLightClusters(m_lights, lightCount, m_view, m_projection, m_clusterWords, m_clusterScratch);
        frame.clusters->write(m_clusterWords.data(), m_clusterWords.size() * sizeof(std::uint32_t));
    }
    frame.ubo->write(&m_frameUbo, sizeof(FrameUBO));
    drawDecals(frame.commandBuffer);
    writeGpuStamp(kGpuStampAfterScene);

    bool bloomStamped = false;
    for (FramePassId pass : framePasses().passes())
    {
        if (!bloomStamped &&
            (pass == FramePassId::Tonemap || pass == FramePassId::DebugGBuffer ||
             pass == FramePassId::DebugOverdraw))
        {
            writeGpuStamp(kGpuStampAfterBloom);
            bloomStamped = true;
        }
        executePass(pass);
        switch (pass)
        {
        case FramePassId::Shadows:
            writeGpuStamp(kGpuStampAfterShadow);
            break;
        case FramePassId::Lighting:
            writeGpuStamp(kGpuStampAfterLight);
            break;
        case FramePassId::Transparent:
            writeGpuStamp(kGpuStampAfterTransparent);
            break;
        case FramePassId::Bloom:
            writeGpuStamp(kGpuStampAfterBloom);
            bloomStamped = true;
            break;
        case FramePassId::Tonemap:
        case FramePassId::DebugGBuffer:
        case FramePassId::DebugOverdraw:
            writeGpuStamp(kGpuStampAfterPost);
            break;
        default:
            break;
        }
    }

    if (m_presentCaptureArmed)
    {
        m_presentCopyRecorded = copyPresentedColor(frame.commandBuffer);
        m_presentCaptureArmed = false;
    }
    if (m_frameTarget)
    {
        blitPresentedInto(frame.commandBuffer, m_frameTarget);
        m_frameTarget = nullptr;
    }

    vkEndCommandBuffer(frame.commandBuffer);

    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    // A frame drawn into an image kept from the one before acquired nothing to wait for,
    // and one that is not presented has nobody waiting for it.
    const bool hidden = m_hiddenFrame;
    m_hiddenFrame = false;
    submit.waitSemaphoreCount = m_imageWasHeld ? 0 : 1;
    submit.pWaitSemaphores = &frame.imageAvailable;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &frame.commandBuffer;
    submit.signalSemaphoreCount = hidden ? 0 : 1;
    submit.pSignalSemaphores = &frame.renderFinished;
    const VkResult submitted = m_device.submitGraphics(submit, frame.inFlight);
    noteCpuRecordEnd();
    if (submitted != VK_SUCCESS)
    {
        frame.gpuStampMask = 0;
        if (submitted == VK_ERROR_DEVICE_LOST)
        {
            gpuLost("vkQueueSubmit(frame)", static_cast<int>(submitted));
        }
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("vkQueueSubmit(frame) failed (VkResult %d)", static_cast<int>(submitted));
        }
    }

    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &frame.renderFinished;
    present.swapchainCount = 1;
    VkSwapchainKHR swapchain = m_swapchain.handle();
    present.pSwapchains = &swapchain;
    present.pImageIndices = &m_imageIndex;
    noteCpuPresentBegin();
    if (m_presentCopyRecorded && submitted == VK_SUCCESS)
    {
        const VkResult waited = vkWaitForFences(m_device.device(), 1, &frame.inFlight, VK_TRUE, kGpuWaitNs);
        if (waited == VK_SUCCESS)
        {
            publishPresentReadback();
        }
        else if (waited == VK_ERROR_DEVICE_LOST || waited == VK_TIMEOUT)
        {
            gpuLost("vkWaitForFences(present readback)", static_cast<int>(waited));
        }
    }
    m_presentCopyRecorded = false;
    if (hidden)
    {
        // Not shown: the image stays acquired for the next frame.
        noteCpuPresentEnd();
        m_imageHeld = submitted == VK_SUCCESS;
        // What this slot now holds is this camera's, which the next frame drawn in it is
        // not: it starts over. The frames that are shown keep to the first slot meanwhile,
        // and the jitter's turn is theirs.
        m_temporal[m_frameIndex].valid = false;
        m_indirectValid[m_frameIndex] = false;
        m_motionWorld[m_frameIndex].clear();
        m_slotShown[m_frameIndex] = 0;
        m_lastSlot = m_frameIndex;
        m_sideFrames = kSideFrames;
        m_frameIndex = 0;
        m_frameOpen = false;
        return;
    }
    const VkResult presented = m_device.queuePresent(present);
    noteCpuPresentEnd();
    if (presented == VK_ERROR_DEVICE_LOST)
    {
        gpuLost("vkQueuePresentKHR", static_cast<int>(presented));
    }
    if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR)
    {
        m_needsResize = true;
    }

    m_lastSlot = m_frameIndex;
    m_slotShown[m_frameIndex] = ++m_shownFrames;
    if (m_sideFrames > 0)
    {
        // A frame of another camera was drawn not long ago: the last slot is kept for the
        // next one.
        --m_sideFrames;
        m_frameIndex = 0;
    }
    else
    {
        m_frameIndex = (m_frameIndex + 1) % kMaxFrames;
    }
    m_frameOpen = false;
    ++m_taaFrame;
}

void VulkanRenderSystem::present()
{
}

bool VulkanRenderSystem::requestPresentedCapture()
{
    m_presentCaptureReady = false;
    m_presentCapture = Image{};
    m_presentCopyRecorded = false;
    const uint32_t width = m_swapchain.extent().width;
    const uint32_t height = m_swapchain.extent().height;
    if (!m_swapchain.supportsColorCopy() || width == 0 || height == 0 || width > 8192 || height > 8192)
    {
        m_presentCaptureArmed = false;
        return false;
    }
    m_presentCaptureArmed = true;
    return true;
}

bool VulkanRenderSystem::requestHiddenCapture()
{
    if (!requestPresentedCapture())
    {
        return false;
    }
    m_hiddenFrame = true;
    return true;
}

bool VulkanRenderSystem::requestHiddenFrameInto(Texture* target)
{
    auto* gpu = target ? static_cast<VulkanGpuTexture*>(target->gpu()) : nullptr;
    if (!gpu || !gpu->image() || m_dynamicUploads.find(target) == m_dynamicUploads.end() || m_presentCaptureArmed)
    {
        return false;
    }
    // A blit between two sRGB formats keeps the picture; from a swapchain that holds the
    // encoded values in a plain format it would encode them again.
    const VkFormat format = m_swapchain.colorFormat();
    const uint32_t width = m_swapchain.extent().width;
    const uint32_t height = m_swapchain.extent().height;
    if ((format != VK_FORMAT_B8G8R8A8_SRGB && format != VK_FORMAT_R8G8B8A8_SRGB) || !m_swapchain.supportsColorCopy() ||
        width == 0 || height == 0)
    {
        return false;
    }
    VkFormatProperties from{};
    VkFormatProperties to{};
    vkGetPhysicalDeviceFormatProperties(m_device.physicalDevice(), format, &from);
    vkGetPhysicalDeviceFormatProperties(m_device.physicalDevice(), VK_FORMAT_R8G8B8A8_SRGB, &to);
    if ((from.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) == 0 ||
        (from.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) == 0 ||
        (to.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) == 0)
    {
        return false;
    }
    m_frameTarget = target;
    m_hiddenFrame = true;
    return true;
}

void VulkanRenderSystem::blitPresentedInto(VkCommandBuffer commandBuffer, Texture* target)
{
    auto* gpu = target ? static_cast<VulkanGpuTexture*>(target->gpu()) : nullptr;
    const VkImage source = m_swapchain.image(m_imageIndex);
    const uint32_t width = m_swapchain.extent().width;
    const uint32_t height = m_swapchain.extent().height;
    // The texture may have gone between the request and the end of the frame (forgetTexture).
    if (!commandBuffer || !gpu || !gpu->image() || m_dynamicUploads.find(target) == m_dynamicUploads.end() ||
        !m_swapchainColorReady || !source || width == 0 || height == 0)
    {
        return;
    }
    const VkPipelineStageFlags readers = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    VkImageMemoryBarrier toSrc{};
    toSrc.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toSrc.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toSrc.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSrc.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.image = source;
    toSrc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(
        commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
        &toSrc);
    // This frame itself may have drawn with the texture (a screen in its own camera's view).
    VkImageMemoryBarrier toDst = toSrc;
    toDst.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toDst.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toDst.image = gpu->image();
    vkCmdPipelineBarrier(commandBuffer, readers, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);

    VkImageBlit region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.srcOffsets[1] = {static_cast<int32_t>(width), static_cast<int32_t>(height), 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstOffsets[1] = {target->width(), target->height(), 1};
    vkCmdBlitImage(
        commandBuffer, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, gpu->image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region,
        VK_FILTER_LINEAR);

    VkImageMemoryBarrier toRead = toDst;
    toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, readers, 0, 0, nullptr, 0, nullptr, 1, &toRead);
    VkImageMemoryBarrier toPresent = toSrc;
    toPresent.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toPresent.dstAccessMask = 0;
    toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier(
        commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1,
        &toPresent);
}

bool VulkanRenderSystem::takePresentedCapture(Image& out)
{
    out = Image{};
    m_presentCaptureArmed = false;
    if (!m_presentCaptureReady)
    {
        return false;
    }
    out = std::move(m_presentCapture);
    m_presentCaptureReady = false;
    return !out.empty();
}

bool VulkanRenderSystem::ensurePresentReadback(VkDeviceSize bytes)
{
    if (bytes == 0 || !m_device.allocator())
    {
        return false;
    }
    if (m_presentReadback && m_presentReadbackSize >= bytes && m_presentReadbackMap)
    {
        return true;
    }
    destroyPresentReadback();

    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = bytes;
    info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{};
    if (!vkCheck(
            vmaCreateBuffer(
                m_device.allocator(), &info, &alloc, &m_presentReadback, &m_presentReadbackAlloc, &mapped),
            "vmaCreateBuffer(present readback)"))
    {
        destroyPresentReadback();
        return false;
    }
    m_presentReadbackMap = mapped.pMappedData;
    m_presentReadbackSize = bytes;
    return m_presentReadbackMap != nullptr;
}

void VulkanRenderSystem::destroyPresentReadback()
{
    if (m_presentReadback && m_device.allocator())
    {
        vmaDestroyBuffer(m_device.allocator(), m_presentReadback, m_presentReadbackAlloc);
    }
    m_presentReadback = VK_NULL_HANDLE;
    m_presentReadbackAlloc = VK_NULL_HANDLE;
    m_presentReadbackMap = nullptr;
    m_presentReadbackSize = 0;
}

bool VulkanRenderSystem::copyPresentedColor(VkCommandBuffer commandBuffer)
{
    m_presentCaptureReady = false;
    m_presentCapture = Image{};
    const VkImage source = m_swapchain.image(m_imageIndex);
    const uint32_t width = m_swapchain.extent().width;
    const uint32_t height = m_swapchain.extent().height;
    if (!commandBuffer || !m_swapchainColorReady || !m_swapchain.supportsColorCopy() || !source || width == 0 ||
        height == 0 || width > 8192 || height > 8192)
    {
        return false;
    }
    const VkFormat format = m_swapchain.colorFormat();
    const bool bgra = format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB;
    const bool rgba = format == VK_FORMAT_R8G8B8A8_UNORM || format == VK_FORMAT_R8G8B8A8_SRGB;
    if (!bgra && !rgba)
    {
        return false;
    }
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4u;
    if (!ensurePresentReadback(bytes))
    {
        return false;
    }

    VkImageMemoryBarrier toSrc{};
    toSrc.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toSrc.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toSrc.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSrc.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.image = source;
    toSrc.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    toSrc.subresourceRange.levelCount = 1;
    toSrc.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &toSrc);

    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = {width, height, 1};
    vkCmdCopyImageToBuffer(commandBuffer, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_presentReadback, 1, &region);

    VkImageMemoryBarrier toPresent = toSrc;
    toPresent.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toPresent.dstAccessMask = 0;
    toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &toPresent);

    m_presentReadbackWidth = width;
    m_presentReadbackHeight = height;
    return true;
}

void VulkanRenderSystem::publishPresentReadback()
{
    const uint32_t width = m_presentReadbackWidth;
    const uint32_t height = m_presentReadbackHeight;
    const VkFormat format = m_swapchain.colorFormat();
    const bool bgra = format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB;
    const bool rgba = format == VK_FORMAT_R8G8B8A8_UNORM || format == VK_FORMAT_R8G8B8A8_SRGB;
    const bool srgb = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB;
    if ((!bgra && !rgba) || !m_presentReadbackMap || width == 0 || height == 0)
    {
        return;
    }
    const std::size_t bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    if (m_presentReadbackSize < bytes)
    {
        return;
    }
    vmaInvalidateAllocation(m_device.allocator(), m_presentReadbackAlloc, 0, m_presentReadbackSize);

    Image image;
    image.width = static_cast<int>(width);
    image.height = static_cast<int>(height);
    image.format = srgb ? PixelFormat::RGBA8Srgb : PixelFormat::RGBA8Unorm;
    image.pixels.resize(bytes);
    const auto* src = static_cast<const std::uint8_t*>(m_presentReadbackMap);
    if (rgba)
    {
        std::memcpy(image.pixels.data(), src, bytes);
    }
    else
    {
        for (std::size_t i = 0; i < bytes; i += 4)
        {
            image.pixels[i] = src[i + 2];
            image.pixels[i + 1] = src[i + 1];
            image.pixels[i + 2] = src[i];
            image.pixels[i + 3] = src[i + 3];
        }
    }
    m_presentCapture = std::move(image);
    m_presentCaptureReady = true;
}

void VulkanRenderSystem::destroyGpuTextures()
{
    waitIdle();
    destroyPresentReadback();
    for (auto& entry : m_dynamicUploads)
    {
        retireDynamicUpload(entry.second, true);
    }
    m_dynamicUploads.clear();
    for (const RetiredStaging& retired : m_retiredStaging)
    {
        vmaDestroyBuffer(m_device.allocator(), retired.buffer, retired.allocation);
    }
    m_retiredStaging.clear();
    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        if (m_sceneGrab[i])
        {
            forgetTexture(m_sceneGrab[i].get());
            m_sceneGrab[i].reset();
        }
        m_sceneGrabReadable[i] = false;
        if (m_indirectFb[i] && m_device.device())
        {
            vkDestroyFramebuffer(m_device.device(), m_indirectFb[i], nullptr);
            m_indirectFb[i] = VK_NULL_HANDLE;
        }
        if (m_indirect[i])
        {
            forgetTexture(m_indirect[i].get());
            m_indirect[i].reset();
        }
        if (m_indirectHistory[i])
        {
            forgetTexture(m_indirectHistory[i].get());
            m_indirectHistory[i].reset();
        }
        m_indirectHistReadable[i] = false;
        m_indirectValid[i] = false;
        if (m_shaftsFb[i] && m_device.device())
        {
            vkDestroyFramebuffer(m_device.device(), m_shaftsFb[i], nullptr);
            m_shaftsFb[i] = VK_NULL_HANDLE;
        }
        if (m_shafts[i])
        {
            forgetTexture(m_shafts[i].get());
            m_shafts[i].reset();
        }
        if (m_shaftsFog[i])
        {
            forgetTexture(m_shaftsFog[i].get());
            m_shaftsFog[i].reset();
        }
        m_shaftsFogReadable[i] = false;
    }
    clearScalarTextures();
    forgetTexture(m_white.get());
    forgetTexture(m_flatNormal.get());
    forgetTexture(m_transparentSprite.get());
    forgetTexture(m_gradeLut.get());
    forgetTexture(m_skyBlankCube.get());
    m_white.reset();
    m_occlusionWhite.reset();
    m_bentBlack.reset();
    m_flatNormal.reset();
    m_transparentSprite.reset();
    m_gradeLut.reset();
    m_neutralGradeLut.reset();
    m_skyBlankCube.reset();
    m_transparentQuad.reset();
}

std::uint32_t VulkanRenderSystem::reserveInstances(std::uint32_t count, InstanceRecord*& out)
{
    out = nullptr;
    if (count == 0 || !m_frameOpen)
    {
        return 0;
    }
    Frame& frame = m_frames[m_frameIndex];
    // The workers that record shadow maps reserve too.
    std::lock_guard<std::mutex> lock(m_instanceMutex);
    if (!frame.instances || !frame.instances->mapped() || count > kMaxFrameInstances - frame.instanceCursor)
    {
        return 0;
    }
    const std::uint32_t first = frame.instanceCursor;
    out = static_cast<InstanceRecord*>(frame.instances->mapped()) + first;
    frame.instanceCursor += count;
    return first;
}

std::uint32_t VulkanRenderSystem::queueSkin(
    const Matrix4* palette,
    std::uint32_t count,
    std::uint32_t& job,
    bool lasting)
{
    job = kNoSkinJob;
    if (!palette || count == 0 || !m_frameOpen || m_skinStride == 0)
    {
        return 0;
    }
    Frame& frame = m_frames[m_frameIndex];
    if (!frame.skin)
    {
        return 0;
    }
    if (count > kMaxSkinBones)
    {
        if (!m_skinBoneOverflow)
        {
            logError("Skin palette exceeds %u bones; extra bones are dropped", kMaxSkinBones);
            m_skinBoneOverflow = true;
        }
        count = kMaxSkinBones;
    }
    if (frame.skinCursor >= kMaxSkinDraws)
    {
        if (!m_skinDrawOverflow)
        {
            logError("Skin palette ring is full (%u draws); later skinned draws use bind pose", kMaxSkinDraws - 1);
            m_skinDrawOverflow = true;
        }
        noteSkinDrawOverflow();
        return 0;
    }
    SkinJob queued;
    queued.poseFirst = static_cast<std::uint32_t>(m_framePoses.take(count));
    queued.count = count;
    queued.offset = frame.skinCursor * m_skinStride;
    if (lasting)
    {
        // Read once, by the worker that needs it: the first touch of a palette is the dear one.
        queued.source = palette;
    }
    else
    {
        // The caller's palette may not outlive this call. Ours lasts the frame.
        std::memcpy(static_cast<void*>(&m_framePoses[queued.poseFirst]), palette, count * sizeof(Matrix4));
    }
    ++frame.skinCursor;
    job = static_cast<std::uint32_t>(m_skinJobs.size());
    m_skinJobs.push_back(queued);
    return queued.offset;
}

void VulkanRenderSystem::runSkinJobs()
{
    if (m_skinJobs.empty())
    {
        return;
    }
    Frame& frame = m_frames[m_frameIndex];
    GpuBuffer* ring = frame.skin.get();
    // Each palette has its own place in the ring and its own shadow draws.
    parallelFor(
        static_cast<std::uint32_t>(m_skinJobs.size()),
        spreadAll() ? 1u : kSkinJobGrain,
        [&](std::uint32_t begin, std::uint32_t end, unsigned) {
            SkinPaletteBlock block;
            for (std::uint32_t i = begin; i < end; ++i)
            {
                const SkinJob& job = m_skinJobs[i];
                Matrix4* palette = &m_framePoses[job.poseFirst];
                if (job.source)
                {
                    std::memcpy(static_cast<void*>(palette), job.source, job.count * sizeof(Matrix4));
                }
                fillSkinPaletteBlock(block, palette, job.count);
                ring->write(&block, sizeof(block), job.offset);
                if (job.shadowCount == 0)
                {
                    continue;
                }
                const std::uint64_t key = shadowPoseKey(palette, job.count);
                for (std::uint32_t s = 0; s < job.shadowCount; ++s)
                {
                    m_shadowDraws[job.shadowFirst + s].poseKey = key;
                }
            }
        });
    m_skinJobs.clear();
}

bool VulkanRenderSystem::ensureWorkerCommands()
{
    Frame& frame = m_frames[m_frameIndex];
    const unsigned workers = jobWorkerCount();
    if (frame.workers.size() < workers)
    {
        frame.workers.resize(workers);
    }
    for (WorkerCommands& worker : frame.workers)
    {
        if (worker.pool)
        {
            continue;
        }
        VkCommandPoolCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        info.queueFamilyIndex = m_device.graphicsFamily();
        if (vkCreateCommandPool(m_device.device(), &info, nullptr, &worker.pool) != VK_SUCCESS)
        {
            worker.pool = VK_NULL_HANDLE;
            return false;
        }
    }
    return true;
}

VkCommandBuffer VulkanRenderSystem::workerCommandBuffer(unsigned worker)
{
    Frame& frame = m_frames[m_frameIndex];
    if (worker >= frame.workers.size() || !frame.workers[worker].pool)
    {
        return VK_NULL_HANDLE;
    }
    WorkerCommands& own = frame.workers[worker];
    if (own.used == own.buffers.size())
    {
        VkCommandBufferAllocateInfo alloc{};
        alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        alloc.commandPool = own.pool;
        alloc.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
        alloc.commandBufferCount = 1;
        VkCommandBuffer made = VK_NULL_HANDLE;
        if (vkAllocateCommandBuffers(m_device.device(), &alloc, &made) != VK_SUCCESS)
        {
            return VK_NULL_HANDLE;
        }
        own.buffers.push_back(made);
    }
    return own.buffers[own.used++];
}

void VulkanRenderSystem::destroyWorkerCommands()
{
    for (Frame& frame : m_frames)
    {
        for (WorkerCommands& worker : frame.workers)
        {
            if (worker.pool)
            {
                // Its command buffers go with it.
                vkDestroyCommandPool(m_device.device(), worker.pool, nullptr);
            }
        }
        frame.workers.clear();
    }
}

std::uint32_t VulkanRenderSystem::uploadSkin(const Matrix4* palette, std::uint32_t count)
{
    if (!palette || count == 0 || !m_frameOpen || m_skinStride == 0)
    {
        return 0;
    }
    Frame& frame = m_frames[m_frameIndex];
    if (!frame.skin)
    {
        return 0;
    }
    if (count > kMaxSkinBones)
    {
        if (!m_skinBoneOverflow)
        {
            logError("Skin palette exceeds %u bones; extra bones are dropped", kMaxSkinBones);
            m_skinBoneOverflow = true;
        }
        count = kMaxSkinBones;
    }
    if (frame.skinCursor >= kMaxSkinDraws)
    {
        if (!m_skinDrawOverflow)
        {
            logError("Skin palette ring is full (%u draws); later skinned draws use bind pose", kMaxSkinDraws - 1);
            m_skinDrawOverflow = true;
        }
        noteSkinDrawOverflow();
        return 0;
    }

    SkinPaletteBlock block;
    fillSkinPaletteBlock(block, palette, count);
    const std::uint32_t offset = frame.skinCursor * m_skinStride;
    frame.skin->write(&block, sizeof(block), offset);
    ++frame.skinCursor;
    return offset;
}

void VulkanRenderSystem::shutdown()
{
    if (!m_device.device())
    {
        m_device.destroy();
        return;
    }

    m_device.waitIdle("vkDeviceWaitIdle(shutdown)");
    destroyWorkerCommands();
    m_fog.destroy();
    m_liquid.destroy();
    m_virtual.destroy();
    m_compute.destroy();
    m_computeReady = false;
    m_meshes.reset();
    destroyGpuTextures();
    m_pipelines.destroy();
    m_programFactory.reset();
    m_bufferFactory.reset();
    m_textureFactory.reset();
    m_descriptors.destroy();
    m_targets.destroy(m_device.device());

    for (Frame& frame : m_frames)
    {
        if (frame.occlusion)
        {
            vkDestroyQueryPool(m_device.device(), frame.occlusion, nullptr);
            frame.occlusion = VK_NULL_HANDLE;
        }
        if (frame.gpuStamp)
        {
            vkDestroyQueryPool(m_device.device(), frame.gpuStamp, nullptr);
            frame.gpuStamp = VK_NULL_HANDLE;
        }
        vkDestroySemaphore(m_device.device(), frame.imageAvailable, nullptr);
        vkDestroySemaphore(m_device.device(), frame.renderFinished, nullptr);
        vkDestroyFence(m_device.device(), frame.inFlight, nullptr);
        frame.ubo.reset();
        frame.instances.reset();
        frame.skin.reset();
        frame = {};
    }

    m_swapchain.destroy();
    m_device.destroy();
    m_window = nullptr;
    m_frameOpen = false;
}

} // namespace mh
